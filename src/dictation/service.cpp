#include "service.hpp"

#include "../asr/chunks.hpp"
#include "../audio/recordings.hpp"
#include "../base/log.hpp"
#include "../base/text.hpp"
#include "../media/start_gate.hpp"
#include "../text/stop_phrase.hpp"

#include <algorithm>

namespace cex {
namespace {

constexpr auto   kPhrasePause    = 400ms;  // The stop phrase is complete after such a pause.
constexpr auto   kCorrectionTime = 4500ms;
constexpr auto   kNoteTime       = 3s;
constexpr size_t kOriginalLimit  = 60;  // Seconds.

using Order   = Machine::Order;
using Phase   = Take::Phase;
using Outcome = DictationResult::Outcome;

void launch(Task<> t) { start(std::move(t)); }  // In a member function, `start` is the one of `Dictation`.

bool is_script(std::string_view name) { return !name.empty() && name != "none" && name != "off"; }
const std::string & script_of(const Mode & mode, const Settings & s) { return mode.transform.empty() ? s.dictation_transform : mode.transform; }
// The question for the page takes time, and most people have no rule for a page.
bool needs_page(const Settings & s) {
    return is_script(s.dictation_transform) || (s.app_modes_enabled && std::ranges::any_of(s.dictation_modes, [](const Mode & m) { return !m.hosts.empty() || is_script(m.transform); }));
}
DictationStatus::Phase phase_of(const Machine & m) {
    using enum DictationStatus::Phase;
    return !m.error().empty() ? error : m.take().listening() ? listening : m.take().active() ? transcribing : idle;
}

}  // namespace

// The clean-up of a text. It starts in the tail of the recording, when the text is probably complete.
struct Dictation::CleanText {
    std::string        raw;
    Cleanup::Options   options;
    std::stop_source   stop;
    Later<std::string> text;
    double             ms = 0;
};

// One dictation. A coroutine that waits holds it, and `stop` tells the coroutine that the dictation is over.
struct Dictation::Work {
    Machine             machine;       // Its state while the user already speaks again.
    std::weak_ptr<Work> before;        // The text of this one comes first.
    Later<bool>         over;
    std::string         pasted;

    explicit Work(std::string_view phrase) : stop_phrase(phrase) {}
    // From now on, nothing calls the service for this dictation.
    void end() {
        stop.request_stop();
        listener.reset();
        on_front.stop();
        transcriber.reset();
        if (clean) clean->stop.request_stop();
    }

    std::stop_source                      stop;
    std::shared_ptr<void>                 models;
    std::optional<TakeTranscriber>        transcriber;
    std::unique_ptr<Microphone::Listener> listener;
    Subscription                          on_front;
    StartGate                             gate;
    float                                 room = 0;  // The quietest moment before the key press.
    StopPhrase                            stop_phrase;
    TextTarget                            place;
    int                                   look     = 0;  // Counts the changes of the place.
    uint64_t                              activity = 0;  // At the release of the key.
    std::string                           live_text, raw;
    std::shared_ptr<CleanText>            clean;
    bool                                  heard          = false;  // The user spoke.
    bool                                  keeps_original = false;
    Recording                             original{};
};

Dictation::Dictation(Parts parts) : parts_(std::move(parts)), auto_submit_(parts_.host, parts_.paster, parts_.screen, [this] { return parts_.activity(); }) {
    connections_ = {
        auto_submit_.changed.connect([this] { update(); }),
        parts_.settings.changed.connect([this](const Settings &) { open_microphone(); }),
        parts_.speech.changed.connect([this] {
            // If the old model still works, the dictation goes on.
            if (!parts_.speech.error().empty() && !(work_ && parts_.speech.state() == Speech::State::ready)) fail("Model load failed");
        }),
        parts_.microphone.failed.connect([this](const std::string &) {
            if (machine_.take().listening()) machine_.take().heard ? stop(Clock::now()) : fail("No microphone input");
        }),
    };
    open_microphone();
}
Dictation::~Dictation() {
    if (work_) work_->end();
    for (const auto & w : waiting_) w->end();
}

void Dictation::open_microphone() {
    const Settings & s = *parts_.settings;
    const bool       ready = s.keep_mic_open && !parts_.away() && parts_.microphone_access() == Access::granted;
    parts_.microphone.configure({ .device = s.mic_uid, .avoid_bluetooth = s.avoid_bt_hfp, .keep_open = ready });
}

// --- The steps of a dictation ---------------------------------------------------------------------------------

Take Dictation::take() const {
    Take t         = machine_.take();
    t.asks         = t.listening() && !(note_ && note_->asks) && Clock::now() >= machine_.started() + asks_after;
    t.return_waits = auto_submit_.waits();
    return t;
}
void Dictation::start(bool hands_free, Time key) {
    auto_submit_.cancel();
    correction_.stop();
    if (machine_.take().finishing()) put_aside();
    obey(machine_.start(hands_free, key));
}
void Dictation::stop(Time key) {
    const Take & t = machine_.take();
    if (t.listening()) work_->activity = parts_.activity();
    obey(machine_.stop(key, !(t.hands_free && parts_.settings->toggle_stop_immediately)));
}
void Dictation::cancel() {
    auto_submit_.cancel();
    keep_words();
    // The text of the dictation before this one can still wait for its app. A touch of the key must not cancel it.
    if (machine_.cancel() == Order::none) return parts_.paster.cancel(), update();
    play(Cue::cancel);
    end(work_, { .outcome = Outcome::cancelled });
}
void Dictation::ask_to_cancel() {
    note(parts_.settings->keep_cancelled_words ? "Press again to cancel (words stay in History)" : "Press again to discard this dictation", true);
}
void Dictation::keep_recording() {
    machine_.keep_recording();
    update();
}

void Dictation::obey(Order order) {
    switch (order) {
        case Order::none: break;
        case Order::record: record(); break;
        case Order::prepare:
            work_->transcriber->prepare();
            parts_.paster.remember();
            break;
        case Order::finish:
            work_->listener->flush();
            work_->listener.reset();
            recorded_ = Clock::now();
            work_->on_front.stop();
            parts_.other_audio.release();
            play(Cue::stop);
            launch(complete(work_));
            break;
        case Order::drop: return play(Cue::cancel), end(work_, {});
        case Order::fail:
            if (work_) keep_failed(*work_);
            return play(Cue::error), end(work_, { .outcome = Outcome::failed });
    }
    update();
}

void Dictation::record() {
    const Settings & s = *parts_.settings;
    note_.reset();
    if (!parts_.microphone.open()) {
        const Access access = parts_.microphone_access();
        if (access == Access::unknown) parts_.ask_for_microphone();
        if (access != Access::granted) return fail(access == Access::denied ? "Microphone denied" : "Allow microphone access");
    }
    const auto w      = work_ = std::make_shared<Work>(s.stop_phrase_text);
    w->models         = parts_.models.use();
    w->keeps_original = std::exchange(original_, false);
    if (parts_.speech.state() == Speech::State::empty) return fail("No speech model installed");
    const bool   free = machine_.take().hands_free;
    const auto   app  = parts_.host.front_app();
    const Mode & mode = mode_for(s, { .app = app.name, .bundle_id = app.bundle_id });

    TakeOptions options{ .speech = parts_.models.options(mode.language) };
    if (Speech * live = parts_.models.live(free)) {
        options.live = [this, weak = std::weak_ptr(w)](const std::string & text) {
            if (const auto x = weak.lock()) read(*x, text);
        };
        if (live != &parts_.speech) options.draft = live, options.draft_language = parts_.models.draft_language(mode.language);
    }
    options.stream_is_final = !options.live && s.streaming && parts_.speech.info().streams;
    options.early           = [this](const std::string & text) {
        if (machine_.take().phase == Phase::tail && parts_.cleanup.ready()) clean(*work_, text);
    };
    w->transcriber.emplace(parts_.speech, std::move(options));

    if (!waiting_.empty()) w->before = waiting_.back();
    // The first word can begin before the key press, but not in the recording before this one.
    const auto before   = std::clamp(std::chrono::duration_cast<std::chrono::milliseconds>(machine_.started() - recorded_), 0ms, Machine::kBefore);
    auto       listener = parts_.microphone.listen(before, [this](const AudioBlock & b) { hear(b); });
    if (!listener) return fail("No microphone input");
    w->listener = std::move(*listener);
    w->gate     = StartGate(machine_.started(), { .hands_free = free, .modifiers_only = only_modifiers ? only_modifiers() : s.hotkey.only_modifiers(), .room = w->room });
    w->on_front = parts_.host.on_front_app([this](const AppInfo & a) { look_at(a); });
    look_at(app);
    // The HUD shows up first.
    on_main([this, stop = w->stop.get_token()] {
        if (!stop.stop_requested()) prepare();
    });
}
// Work that would cost time after the release.
void Dictation::prepare() {
    const Settings & s = *parts_.settings;
    parts_.sounds.prepare();
    parts_.host.prepare();
    parts_.paster.remember();
    parts_.cleanup.warm();
    if (const auto & script = script_of(mode_for(s, work_->place), s); is_script(script) && prepare_script) prepare_script(script);
}

void Dictation::hear(const AudioBlock & b) {
    Work &     w   = *work_;
    const auto now = Clock::now();
    w.transcriber->feed(b.pcm);
    if (w.keeps_original && w.original.samples.size() < kOriginalLimit * static_cast<size_t>(b.original_rate)) {
        w.original.samples.append_range(b.original);
        w.original.rate = static_cast<int>(b.original_rate);
    }
    if (w.listener) {
        w.heard |= b.speech;
        machine_.hear(b, now);
        w.gate.hear(b.rms, b.speech, b.pcm.size(), now);
        announce(now);
        const Take & t = machine_.take();
        if (t.hands_free && t.listening() && machine_.pause() >= kPhrasePause && w.stop_phrase.after_silence()) return stop(now);
        update();
    } else {  // This block is older than the key press. A voice in it does not mean that the user dictates.
        w.room = w.room > 0 ? std::min(w.room, b.rms) : b.rms;
    }
    audio(b);
}
void Dictation::read(Work & w, const std::string & live_text) {
    w.live_text = live_text;
    if (&w != work_.get()) return;  // The user already speaks again.
    const Take & t = machine_.take();
    if (parts_.settings->stop_phrase_enabled && t.hands_free && t.listening() && w.stop_phrase.hears(live_text)) return stop(Clock::now());
    update();
}

// --- The place of the text ------------------------------------------------------------------------------------

// The other app answers later. If the place changes again, the old answers do not count.
void Dictation::look_at(const AppInfo & app) {
    const Settings & s = *parts_.settings;
    Work &           w = *work_;
    if (s.return_to_app && w.look && app.bundle_id != w.place.bundle_id) return;  // The text goes to the first app.
    w.place = { .app = app.name, .bundle_id = app.bundle_id };
    ++w.look;
    if (s.ax_continuation_enabled || s.screen_vocab_enabled) launch(read_text(work_, w.look));
    if (needs_page(s)) launch(read_page(work_, w.look));
    update();
}
Task<> Dictation::read_text(WorkPtr w, int look) {
    const ScreenText t = co_await parts_.screen.text();
    if (w->stop.stop_requested() || w->look != look) co_return;
    w->place.before_caret = t.before;
    if (!parts_.settings->screen_vocab_enabled) co_return;
    w->place.screen_words = screen_words(std::format("{}\n{}{}", t.title, t.before, t.after));
    // After the recording, new words would stop the work of the model.
    if (w->listener && !w->place.screen_words.empty()) w->transcriber->set_vocabulary(speech_vocabulary(*parts_.settings, w->place.screen_words));
}
Task<> Dictation::read_page(WorkPtr w, int look) {
    auto url = co_await parts_.screen.page_url();
    if (!w->stop.stop_requested() && w->look == look) w->place.host = std::move(url);
}

void Dictation::clicked(Fn<void()> elsewhere) {
    if (work_ && work_->listener) launch(follow_click(work_, std::move(elsewhere)));
}
Task<> Dictation::follow_click(WorkPtr w, Fn<void()> elsewhere) {
    const AppInfo before = parts_.host.front_app();
    const bool    text   = co_await parts_.screen.in_text_field();
    if (w->stop.stop_requested() || !w->listener) co_return;
    const AppInfo now = parts_.host.front_app();
    if (elsewhere && !text && now == before) elsewhere();
    if (!w->stop.stop_requested() && w->listener) look_at(now);
}

// --- After the recording --------------------------------------------------------------------------------------

// If the text is the same as before, the work goes on. Another text or another mode starts it again.
void Dictation::clean(Work & w, const std::string & raw, std::string_view language) {
    const Settings &  s    = *parts_.settings;
    const Mode &      mode = mode_for(s, w.place);
    const std::string file = parts_.models.file(), text = prepare_transcript(raw);
    Cleanup::Options  options{ mode.style, family_of(parts_.speech.info().architecture, file) };
    if (!wants_cleanup(s, mode, file, language, text)) options.style = Style::verbatim;
    if (w.clean && w.clean->raw == text && w.clean->options == options) return;
    if (w.clean) w.clean->stop.request_stop();
    w.clean = std::make_shared<CleanText>(text, options);
    launch([](Cleanup & cleanup, std::shared_ptr<CleanText> t) -> Task<> {
        const auto begin   = Clock::now();
        auto       cleaned = co_await cleanup.run(t->raw, t->options, t->stop.get_token());
        t->ms              = ms_since(begin);
        t->text.set(std::move(cleaned));
    }(parts_.cleanup, w.clean));
}

Task<> Dictation::complete(WorkPtr w) {
    const auto stop    = w->stop.get_token();
    const auto started = machine_.started(), released = machine_.released();
    const auto heard   = co_await w->transcriber->finish();
    if (stop.stop_requested()) co_return;
    if (!heard) co_return fail(w, parts_.speech.state() == Speech::State::failed ? "ASR model unavailable" : "Transcription failed");
    w->raw = heard->text;
    clean(*w, w->raw, heard->language);
    const auto text = co_await w->clean->text;
    if (stop.stop_requested()) co_return;
    // If the one before this one ends without a text, the one before that is the next to wait for: see `end`.
    while (const auto before = w->before.lock()) {
        machine_of(*w).wait();
        co_await before->over;
        if (stop.stop_requested()) co_return;
        if (!before->pasted.empty() && before->place.bundle_id == w->place.bundle_id) w->place.before_caret = before->place.before_caret + before->pasted;
    }
    const Settings &  s          = *parts_.settings;
    const Mode        mode       = mode_for(s, w->place);
    const std::string file       = parts_.models.file();
    const double      cleanup_ms = w->clean->ms;

    TextAction action = finish_transcript(text, s, mode, w->place, &last_, parts_.activity(), &w->stop_phrase);
    // If the user already speaks again, the end of this dictation makes no sound.
    const auto finish = [&](Cue c) {
        machine_of(*w).done();
        if (w == work_) play(c);
    };
    if (action.kind == TextAction::Kind::undo) {
        machine_of(*w).done();
        undo_last();
        if (w == work_ && machine_.error().empty()) play(Cue::done);
        co_return end(w, {});
    }
    if (action.text.empty()) co_return finish(Cue::cancel), end(w, {});

    DictationResult result{ .outcome = Outcome::text, .text = action.text, .raw = w->raw, .app = w->place.bundle_id };
    if (take_text && take_text(result.text)) {
        result.outcome = Outcome::taken;
        co_return finish(Cue::done), end(w, result);
    }
    if (const std::string script = script_of(mode, s); is_script(script) && run_script) {
        // The space at the start continues the sentence before the caret. A script does not need to know it.
        const bool space = action.text.starts_with(' ');
        action.text      = co_await transform(w, script, action.text.substr(space));
        if (stop.stop_requested()) co_return;
        if (action.text.empty()) co_return finish(Cue::cancel), end(w, {});
        if (space && !std::string_view(" \n").contains(action.text[0])) action.text.insert(0, 1, ' ');
        result.text = action.text;
    }
    insert_clipboard(action.text, s, [] { return clipboard::text(); });

    machine_of(*w).done();
    w->pasted = action.text;
    paste(action, mode, *w, released);
    result.release_to_paste_ms = ms_since(released);

    // Everything else can wait until here.
    const Loudness & loudness = w->transcriber->loudness();
    log("dictation: the paste came {:.1f} ms after the release; speech {:.1f} ms, clean-up {:.1f} ms; {:.1f} s, voice {:.0f} dB, room {:.0f} dB, {} characters, live {}", result.release_to_paste_ms,
        heard->run_ms, cleanup_ms, heard->audio_ms / 1000, loudness.voice(), loudness.room(), w->raw.size(), w->live_text.size());
    last_      = { result.text, result.app, parts_.activity() };
    last_text_ = result.text;
    result.history_id = write_history({ .audio_ms   = static_cast<uint32_t>((released - started) / 1ms),
                                        .asr_ms     = static_cast<uint32_t>(heard->run_ms),
                                        .cleanup_ms = static_cast<uint32_t>(cleanup_ms),
                                        .text       = result.text,
                                        .app        = result.app,
                                        .raw        = result.raw,
                                        .model      = file }, take_recording(*w));
    if (w == work_ && machine_.error().empty()) play(Cue::done);
    end(w, result);
}

// A script can wait for a program or for the network. The text comes without it if it needs too much time.
Task<std::string> Dictation::transform(WorkPtr w, std::string script, std::string text) {
    const Later<std::string> answer;
    const auto               late = Timer::once(script_limit, [answer, text] { answer.set(text); });
    machine_of(*w).wait();
    update();
    launch([](Fn<Task<std::string>(std::string, std::string, const TextTarget &)> & run, WorkPtr from, std::string name, std::string before, Later<std::string> to) -> Task<> {
        to.set(co_await run(std::move(name), std::move(before), from->place));
    }(run_script, w, std::move(script), std::move(text), answer));
    co_return co_await answer;
}

void Dictation::paste(const TextAction & action, const Mode & mode, const Work & w, Time released) {
    const Settings &  s   = *parts_.settings;
    const std::string app = w.place.bundle_id;
    // If the user wants a Return only on this page, the page must still be there.
    const bool        only_page = mode.send && !mode_for(s, { .app = w.place.app, .bundle_id = app }).send;
    AutoSubmit::Order order{ .app = app, .page = only_page ? w.place.host : "", .released = released, .activity = w.activity };
    parts_.paster.paste({ .text      = action.text,
                          .app       = s.return_to_app ? app : "",
                          .clipboard = s.copy_only ? Paste::Clipboard::only : s.keep_on_clipboard ? Paste::Clipboard::keep : Paste::Clipboard::restore,
                          .done      = [this, alive = alive_.weak(), send = action.send && &w == work_.get(), copied = s.copy_only, text = action.text, order = std::move(order)](const Result<> & pasted) mutable {
                              if (alive.expired()) return;
                              if (!pasted) return warn(pasted.error().message);
                              if (copied) return;
                              if (send) return auto_submit_.schedule(std::move(order), [this] { last_ = {}; });
                              const auto size = trim(text).size();
                              if (!parts_.settings->ax_continuation_enabled || size < 3 || size > 240) return;
                              correction_ = Timer::once(kCorrectionTime, [this, text, app = order.app] { launch(look_for_correction(text, app)); }, 500ms);
                          } });
}

// People often correct a name directly after the paste. The vocabulary can learn it.
Task<> Dictation::look_for_correction(std::string pasted, std::string app) {
    const auto alive = alive_.weak();
    if (machine_.take().active() || parts_.host.front_app().bundle_id != app) co_return;
    const ScreenText t = co_await parts_.screen.text();
    if (alive.expired() || !t.knows_caret) co_return;
    if (const auto c = find_correction(pasted, t.before + t.after, *parts_.settings)) corrected(*c);
}

// A new entry names its recording at once, because each later change of an entry writes the whole history again.
int64_t Dictation::write_history(Entry entry, Recording recording) {
    if (parts_.settings->history_retention == Retention::off) return 0;
    const size_t size = recording.samples.size();
    std::string  name;
    entry.created_ms = now_ms();
    const auto id    = parts_.history.add(entry, [&](Entry & e) {
        if (size) e.audio = name = recording_name(e.id), e.audio_bytes = recording_bytes(size);
    });
    if (!id) return log("cannot write the history: {}", id.error().message), 0;
    if (size) launch(save(*id, std::move(recording)));
    return *id;
}
Task<> Dictation::save(int64_t id, Recording recording) {
    const auto alive  = alive_.weak();
    const auto folder = parts_.history.recordings();
    ++saving_;
    co_await background(Qos::utility);
    const auto saved = save_recording(folder, id, recording.samples, recording.rate);
    auto       gone  = id % 16 == 0 ? trim_recordings(folder) : std::vector<std::string>{};
    if (!saved) gone.push_back(recording_name(id)), log("cannot save the recording: {}", saved.error().message);
    co_await main_thread();
    if (alive.expired()) co_return;
    --saving_;
    if (const auto done = parts_.history.forget_recordings(gone); !done) log("cannot write the history: {}", done.error().message);
}

Dictation::Recording Dictation::take_recording(Work & w) const {
    if (!parts_.settings->save_audio) return {};
    return w.original.samples.empty() ? Recording{ w.transcriber->audio(), kSampleRate } : std::move(w.original);
}
// After an error, the history keeps the words until then and the recording. "Transcribe again" makes the text from it.
void Dictation::keep_failed(Work & w) {
    if (!w.heard) return;
    const std::string words  = w.raw.empty() ? w.transcriber->text() : w.raw;
    const auto        length = static_cast<uint32_t>(samples_to_ms(w.transcriber->audio().size()));
    Recording         sound  = take_recording(w);
    if (has_words(words) || !sound.samples.empty()) write_history({ .audio_ms = length, .app = w.place.bundle_id, .raw = trim(words), .model = parts_.models.file() }, std::move(sound));
}
// A cancelled dictation stays in the history without a final text, if the user wants it.
void Dictation::keep_words() {
    if (!work_ || !parts_.settings->keep_cancelled_words) return;
    const auto raw    = trim(work_->raw.empty() ? work_->live_text : work_->raw);
    const auto length = static_cast<uint32_t>((Clock::now() - machine_.started()) / 1ms);
    if (has_words(raw)) write_history({ .audio_ms = length, .app = work_->place.bundle_id, .raw = raw, .model = parts_.models.file() });
}

// --- What the app sees ----------------------------------------------------------------------------------------

void Dictation::note(std::string text, bool asks) {
    note_ = { std::move(text), Clock::now() + kNoteTime, asks };
    update();
}
// Shows an error. A dictation that runs goes on.
void Dictation::warn(std::string message) { machine_.take().active() ? note(std::move(message)) : fail(std::move(message)); }
// Shows an error. A dictation that runs ends.
void Dictation::fail(std::string message) {
    const bool active = machine_.take().active();
    const auto order  = machine_.fail(std::move(message), Clock::now());
    if (active) return obey(order);
    play(Cue::error);
    update();
}
void Dictation::fail(WorkPtr w, std::string message) {
    if (w == work_) return fail(std::move(message));
    keep_failed(*w);
    log("the last dictation: {}", message);
    warn("Last dictation failed");
    end(std::move(w), { .outcome = Outcome::failed });
}
void Dictation::end(WorkPtr w, const DictationResult & result) {
    if (w) w->end();
    if (w == work_) work_.reset(), parts_.other_audio.release();
    std::erase(waiting_, w);
    // The one after this one now comes after the one before it.
    const auto follow = [&](const WorkPtr & next) {
        if (next && w && next->before.lock() == w) next->before = w->before;
    };
    std::ranges::for_each(waiting_, follow), follow(work_);
    update();
    finished(result);
    if (w) w->over.set(true);
}

// The user speaks again before the text of this dictation is there.
void Dictation::put_aside() {
    work_->machine = std::exchange(machine_, {});
    waiting_.push_back(std::exchange(work_, {}));
}
// The new recording ended without a text, so the dictation before it is again the one that the user sees and can cancel.
void Dictation::take_back() {
    if (work_ || waiting_.empty() || !machine_.error().empty()) return;
    work_ = std::move(waiting_.back());
    waiting_.pop_back();
    machine_ = work_->machine;
}
Machine & Dictation::machine_of(Work & w) { return &w == work_.get() ? machine_ : w.machine; }

void Dictation::play(Cue c) {
    if (work_ && !work_->gate.allows(c)) return;
    parts_.sounds.play(c);
    cue(c);
}
// The start sound comes, and other audio gets quiet, when the dictation is real.
void Dictation::announce(Time now) {
    if (!machine_.take().listening()) return;
    if (work_->gate.take_sound(now)) play(Cue::start);
    if (work_->gate.take_other_audio(now)) parts_.other_audio.engage(parts_.settings->while_dictating_media);
}

void Dictation::update() {
    take_back();
    if (note_ && (!machine_.take().listening() || Clock::now() >= note_->end)) note_.reset();
    DictationStatus s{ .phase = phase_of(machine_), .hands_free = machine_.take().hands_free, .message = machine_.error(), .started = machine_.started() };
    if (work_) s.live_text = work_->live_text, s.app = work_->place.bundle_id;
    if (note_) s.message = note_->text;
    if (s != status_) {
        status_ = std::move(s);
        changed(status_);
    }
    if (const Take now = take(); now != told_) {
        told_ = now;
        take_changed();
    }
    set_timer();
}
void Dictation::set_timer() {
    auto next = machine_.deadline();
    if (machine_.take().listening()) next = work_->gate.next();
    for (const auto & w : waiting_)
        if (const auto end = w->machine.deadline(); end && (!next || *end < *next)) next = end;
    if (next == due_) return;
    due_   = next;
    timer_ = !next ? Timer() : Timer::once(*next - Clock::now(), [this] {
        due_.reset();
        const auto now = Clock::now();
        announce(now);
        for (const auto & w : std::vector(waiting_))
            if (w->machine.tick(now) == Order::fail) fail(w, w->machine.error());
        obey(machine_.tick(now));
    });
}

// --- Commands -------------------------------------------------------------------------------------------------

void Dictation::undo_last() {
    auto_submit_.cancel();
    if (!parts_.paster.undo()) warn("Undo failed");
}
std::string Dictation::last_text() const {
    std::string text = last_text_;
    if (const auto history = text.empty() ? parts_.history.open() : History{}) history->search({}, [&](const Entry & e) { return text = e.text, text.empty(); });
    return text;
}
Result<> Dictation::keep_original_sound(bool on) {
    const Settings & s = *parts_.settings;
    if (machine_.take().active()) return cex::fail("dictation in progress");
    if (on && (!s.save_audio || s.history_retention == Retention::off)) return cex::fail("recording history disabled");
    original_ = on;
    return {};
}

}  // namespace cex
