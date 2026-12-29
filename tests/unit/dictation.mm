#include "audio/devices.hpp"
#include "audio/file.hpp"
#include "check.hpp"
#include "dictation/retranscriber.hpp"
#include "dictation/service.hpp"
#include "media/output.hpp"
#include "media/synth.hpp"
#include "paste_fakes.h"

#include <cmath>
#include <deque>
#include <map>
#include <mutex>
#include <sys/stat.h>
#include <thread>

namespace cex {

// Plays a script such as "0 hold:record | 400 speech 200 | 500 stop:prepare | 660 tick:finish". The numbers are the time and
// the length of the audio in milliseconds, and the word after the colon is the order that must come.
struct MachineTest {
    Machine          m;
    std::deque<bool> loud{ false, false, false, false, false };  // The last tenth of a second, in steps of 20 ms.

    static Machine::Time at(int ms) { return Machine::Time(1h) + ms * 1ms; }
    int due() const { return m.deadline() ? static_cast<int>((*m.deadline() - at(0)) / 1ms) : -1; }

    bool play(std::string_view script) {
        using Order = Machine::Order;
        static const std::map<std::string_view, Order> kOrders{ { "", Order::none },     { "record", Order::record }, { "prepare", Order::prepare },
                                                                { "finish", Order::finish }, { "drop", Order::drop },     { "fail", Order::fail } };
        for (const auto step : split(script, '|')) {
            const auto words = split_words(step);
            const auto event = split(words[1], ':');
            const auto now   = at(*parse_number<int>(words[0]));
            Order      order = Order::none;
            if (event[0] == "hold" || event[0] == "tap") order = m.start(event[0] == "tap", now);
            else if (event[0] == "stop") order = m.stop(now);
            else if (event[0] == "stop!") order = m.stop(now, false);
            else if (event[0] == "cancel") order = m.cancel();
            else if (event[0] == "error") order = m.fail("Transcription failed", now);
            else if (event[0] == "tick") order = m.tick(now);
            else if (event[0] == "done") m.done();
            else {
                const int                ms = *parse_number<int>(words[2]);
                const std::vector<float> pcm(ms_to_samples(ms));
                const bool               speech = event[0] == "speech", noise = event[0] == "noise", soft = event[0] == "soft";
                for (int i = 0; i < ms / 20; ++i) loud.pop_front(), loud.push_back(speech || noise || soft);
                m.hear({ .pcm = pcm, .peak = speech ? 0.3f : noise ? 0.01f : 0.0001f, .speech = speech, .quiet = !speech && !noise, .silent = std::ranges::count(loud, true) < 3 }, now);
            }
            if (const auto want = kOrders.at(event.size() > 1 ? event[1] : ""); order != want) {
                std::println("    {} gives order {}", trim(step), static_cast<int>(order));
                return false;
            }
        }
        return true;
    }
};
using Phase = Take::Phase;

TEST("machine: a hands-free dictation, an error, and a model that does not answer") {
    MachineTest t;
    CHECK(t.play("0 tap:record | 400 speech 400 | 500 stop:prepare | 659 tick") && t.m.take().phase == Phase::tail && t.m.take().hands_free);
    CHECK(t.play("660 tick:finish | 700 stop | 700 tap | 750 error:fail") && !t.m.take().active() && t.m.error() == "Transcription failed" && t.due() == 2150);
    CHECK(t.play("2149 tick") && !t.m.error().empty() && t.play("2150 tick") && t.m.error().empty() && t.due() == -1);
    CHECK(t.play("5000 tap:record | 5200 speech 200 | 5300 stop:prepare | 5460 tick:finish") && t.due() == 35'920);
    CHECK(t.play("35919 tick | 35920 tick:fail") && t.m.error() == "Transcription timed out");
    CHECK(t.play("35921 tap:record | 35922 speech 200 | 35923 stop:prepare | 36083 tick:finish"));
    t.m.wait();  // The next step has a limit of its own.
    CHECK(t.due() == -1 && t.play("99999 tick | 99999 done | 35990 error:fail") && t.m.error() == "Transcription failed" && t.due() == 37'390);
    CHECK(t.play("36000 cancel") && t.m.error().empty());  // Hides the error.
    CHECK(t.play("36000 error:fail | 36100 hold:record") && t.m.error().empty());
}
TEST("machine: a hold, and a second press in the tail") {
    MachineTest t;
    CHECK(t.play("0 hold:record | 90 stop:drop | 91 stop | 91 cancel | 1000 hold:record | 1250 speech 200 | 1600 stop:prepare | 1700 hold") && t.m.take().listening() && t.due() == -1);
    CHECK(t.play("2000 stop:prepare | 2160 tick:finish | 2200 cancel:drop | 2300 cancel | 2300 tick") && !t.m.take().active());
    CHECK(t.play("3000 hold:record | 3020 cancel:drop | 4000 hold:record | 4100 speech 100 | 4200 error:fail") && !t.m.take().active());
    CHECK(t.play("5000 hold:record"));
    t.m.keep_recording();
    CHECK(t.play("5090 stop:prepare") && t.m.take().hands_free);
}
TEST("machine: the length of the tail") {
    struct {
        std::string_view script;
        int              due;
    } constexpr kCases[] = {
        { "0 hold:record | 340 speech 100 | 400 stop:prepare", 560 },
        { "0 hold:record | 240 speech 100 | 500 quiet 260 | 500 stop:prepare", 550 },
        { "0 hold:record | 285 speech 100 | 400 quiet 115 | 400 stop:prepare", 450 },
        { "0 hold:record | 285 speech 100 | 400 quiet 60 | 400 stop:prepare", 460 },
        { "0 hold:record | 285 speech 100 | 400 quiet 40 | 400 stop:prepare", 560 },
        // The word ends before or after the release. The tail ends after a short silence.
        { "0 hold:record | 380 speech 100 | 400 quiet 20 | 400 stop:prepare | 420 quiet 20 | 440 quiet 20 | 460 quiet 20", 500 },
        { "0 hold:record | 400 speech 100 | 400 stop:prepare | 440 speech 40 | 460 quiet 20 | 480 quiet 20 | 500 quiet 20 | 520 quiet 20", 560 },
        { "0 hold:record | 285 speech 100 | 400 quiet 260 | 410 noise 20 | 420 stop:prepare", 470 },  // The key.
        { "0 hold:record | 285 speech 100 | 400 quiet 260 | 480 noise 80 | 490 stop:prepare", 650 },  // The noise can be a soft consonant.
        { "0 hold:record | 285 speech 100 | 400 quiet 260 | 410 speech 40 | 420 stop:prepare | 440 speech 20", 580 },  // A new word.
        { "0 hold:record | 285 quiet 200 | 400 stop:prepare", 560 },                                  // Nobody spoke before the pause.
        // The user still speaks.
        { "0 hold:record | 350 speech 100 | 420 stop:prepare | 520 speech 20 | 540 speech 20 | 560 speech 20", 660 },
        { "0 hold:record | 350 speech 100 | 420 stop:prepare | 440 quiet 20 | 565 speech 40", 590 },
        { "0 hold:record | 350 speech 100 | 420 stop:prepare | 575 speech 20 | 577 quiet 20 | 579 speech 20", 675 },
        { "0 hold:record | 350 speech 100 | 420 stop:prepare | 800 speech 200", 840 },
        { "0 hold:record | 240 speech 100 | 500 quiet 260 | 500 stop:prepare | 520 noise 20", 550 },  // The key.
        { "0 hold:record | 240 speech 100 | 500 quiet 260 | 500 stop:prepare | 520 noise 20 | 540 noise 20", 565 },
        { "0 hold:record | 240 speech 100 | 500 quiet 260 | 500 stop:prepare | 520 noise 20 | 540 noise 20 | 560 noise 20", 660 },
        { "0 hold:record | 240 speech 100 | 500 quiet 260 | 500 stop:prepare | 520 quiet 20", 550 },
        // A soft word after a pause. It is louder than the room, but the pause goes on for the other rules.
        { "0 hold:record | 240 speech 100 | 500 quiet 260 | 620 soft 120 | 620 stop:prepare | 640 soft 20", 780 },
        { "0 hold:record | 240 speech 100 | 500 quiet 260 | 560 soft 60 | 620 quiet 60 | 620 stop:prepare", 680 },
        { "0 hold:record | 240 speech 100 | 500 quiet 260 | 540 soft 40 | 540 stop:prepare | 560 soft 20", 700 },
    };
    for (const auto & c : kCases) {
        MachineTest t;
        CHECK(t.play(c.script));
        CHECK_EQ(t.due(), c.due);
    }
}
TEST("machine: without a tail, and without a voice") {
    MachineTest t;
    CHECK(t.play("0 tap:record | 200 speech 200 | 300 stop!:finish | 320 done") && !t.m.take().active());
    CHECK(t.play("1000 hold:record | 1400 quiet 400 | 1500 stop:prepare | 1660 tick:drop"));          // A silent microphone.
    CHECK(t.play("2000 hold:record | 2400 noise 400 | 2500 stop:prepare | 2660 tick:finish"));       // A soft voice.
    CHECK(t.m.take().phase == Phase::finishing && !t.m.take().heard);
}

// --- The whole way, with a fake microphone, a fake model, and a fake app in front ---

namespace {

// What the speech model hears. Silence has no words.
struct Brain {
    std::mutex                 lock;
    std::string                words;
    std::map<size_t, std::string> by_length;  // The words of each recording that has at least this many samples.
    std::optional<std::string> live;  // The next live text.
    std::string                live_language;
    SpeechOptions              options;
    std::atomic<int>           runs = 0, slow_ms = 0, fails = 0;  // `fails`: the next runs that end with an error.
    std::atomic<bool>          broken = false;

    void set(std::string_view w) {
        const std::lock_guard g(lock);
        words = w;
    }
    void write(std::string_view text) {
        const std::lock_guard g(lock);
        live = text;
    }
} brain;

struct FakeModel final : Recognizer {
    SpeechInfo info_;
    explicit FakeModel(const LoadOptions & o) : info_{ .architecture = "parakeet", .streams = o.path.contains("unified") } {}
    const SpeechInfo & info() const override { return info_; }
    Result<Transcript> run(std::span<const float> pcm, const SpeechOptions & options, std::stop_token stop) override {
        if (std::ranges::all_of(pcm, [](float x) { return x == 0; })) return Transcript{};  // `Speech::warm_up`.
        for (int i = brain.slow_ms; i > 0 && !stop.stop_requested(); --i) std::this_thread::sleep_for(1ms);
        if (stop.stop_requested()) return std::unexpected(kCancelled);
        const std::lock_guard g(brain.lock);
        ++brain.runs;
        brain.options = options;
        if (brain.fails > 0) return --brain.fails, fail("the engine is broken");
        return Transcript{ .text = brain.by_length.empty() ? brain.words : std::prev(brain.by_length.upper_bound(pcm.size()))->second, .run_ms = 5 };
    }
    Result<>                           begin(const SpeechOptions & o) override {
        const std::lock_guard g(brain.lock);
        return brain.live_language = o.language, Result<>();
    }
    Result<std::optional<std::string>> feed(std::span<const float>, std::stop_token) override {
        const std::lock_guard g(brain.lock);
        return std::exchange(brain.live, {});
    }
    Result<Transcript> finish(std::stop_token) override {
        const std::lock_guard g(brain.lock);
        return Transcript{ .text = "streamed " + brain.words };
    }
    void reset() override {}
};
Result<const EngineLibrary *> library() {
    static constexpr EngineLibrary kLibrary{ .open = [](const LoadOptions & o) -> Result<std::unique_ptr<Recognizer>> {
                                                if (brain.broken) return fail("a bad file");
                                                return std::make_unique<FakeModel>(o);
                                            },
                                             .transcribe_file = nullptr };
    return &kLibrary;
}

struct FakeInputs final : InputHardware {
    struct State {
        std::mutex            lock;
        Inputs                inputs{ { { "built-in", "Microphone", false, true } }, "built-in" };
        std::shared_ptr<Tape> tape;
        bool                  works = true;
    };
    std::shared_ptr<State> s;
    explicit FakeInputs(std::shared_ptr<State> state) : s(std::move(state)) {}
    Inputs inputs() override { return s->inputs; }
    Result<Open> open(const std::string &, Fn<void()> ready, Fn<void()>) override {
        const std::lock_guard g(s->lock);
        if (!s->works) return fail("the device is broken");
        s->tape = std::make_shared<Tape>(48'000, std::move(ready));
        return Open{ s->tape, std::make_shared<int>() };
    }
    std::shared_ptr<void> watch(Fn<void()>) override { return std::make_shared<int>(); }
};

// The log is a list of words. Another thread writes some of them.
struct Log {
    std::mutex  lock;
    std::string text;
    void add(std::string_view word) {
        const std::lock_guard g(lock);
        text += std::format("{}{}", text.empty() ? "" : " ", word);
    }
    bool is(std::string_view words) {
        const std::lock_guard g(lock);
        return text == words;
    }
};
struct FakeOutput final : Output {
    Log & log;
    bool  silent = false;
    explicit FakeOutput(Log & l) : log(l) {}
    std::string           device() override { return "speakers"; }
    std::shared_ptr<void> watch(Fn<void()>) override { return {}; }
    bool                  playing() override { return true; }
    std::optional<float>  volume(const std::string &) override { return 0.5f; }
    bool                  set_volume(const std::string &, float) override { return true; }
    std::optional<bool>   muted(const std::string &) override { return silent; }
    bool                  set_muted(const std::string &, bool on) override { return log.add(on ? "mute" : "unmute"), silent = on, true; }
    bool                  muffle() override { return false; }
    void                  unmuffle(const Fn<bool()> &) override {}
    void                  forget_muffle() override {}
    std::shared_ptr<void> pause_players() override { return {}; }
};
struct SilentSpeaker final : Speaker {
    void open() override {}
    void play(std::shared_ptr<const Clip>, float) override {}
    void close() override {}
};

constexpr const char * kMain  = "parakeet-unified-en-0.6b-Q8_0.gguf";  // This model writes live words.
constexpr const char * kOther = "cohere-transcribe-2.0-Q8_0.gguf";

struct DictationTest {
    TempFolder                         dir;
    PrivateClipboard                   clipboard;
    SettingsStore                      settings{ dir / "settings.json" };
    HistoryStore                       history{ dir / "history.cexlog", dir / "recordings" };
    std::shared_ptr<FakeInputs::State> inputs = std::make_shared<FakeInputs::State>();
    Microphone                         microphone{ std::make_unique<FakeInputs>(inputs) };
    Speech                             speech{ library };
    Cleanup                            cleanup;
    Models                             models{ settings, { .own = dir / "models", .hex = dir / "none", .offers = {} } };
    ModelKeeper                        keeper{ settings, models, speech, cleanup, library };
    Log                                other_audio_log;
    Sounds                             sounds{ settings, std::make_unique<SilentSpeaker>() };
    OtherAudioGuard                    other_audio{ std::make_unique<FakeOutput>(other_audio_log), "" };
    FakeHost                           host;
    Paster                             paster{ host };
    std::shared_ptr<FakeElement>       focus = std::make_shared<FakeElement>();
    std::chrono::milliseconds          slow_app{};
    Screen                             screen{ [this](auto, auto) { return std::this_thread::sleep_for(slow_app), std::make_unique<FakeElement>(*focus); } };
    uint64_t                           activity = 0;
    Access                             access   = Access::granted;
    bool                               away     = false;
    std::optional<Dictation>           dictation;
    std::string                        log;  // The phases, the cues, and the outcomes.
    DictationResult                    result;
    size_t                             samples = 0;  // In the recording.
    std::vector<Subscription>          connections;

    explicit DictationTest(std::initializer_list<const char *> files = { kMain }) {
        brain.set(""), brain.by_length.clear(), brain.live.reset(), brain.runs = 0, brain.slow_ms = 0, brain.fails = 0, brain.broken = false;
        clipboard::copy("old");
        CHECK(make_folders(dir / "models") && make_folders(dir / "recordings"));
        for (const auto * file : files) CHECK(write_file(dir / std::format("models/{}", file), std::string(1'000'000, '\0')));
        models.refresh();
        keeper.start();
        dictation.emplace(Dictation::Parts{ settings, history, microphone, speech, cleanup, keeper, sounds, other_audio, host, paster, screen, [this] { return activity; },
                                            [this] { return access; }, [this] { note("ask"); }, [this] { return away; } });
        connections.push_back(dictation->changed.connect([this, before = std::string("idle")](const DictationStatus & s) mutable {
            const auto phase = std::array{ "idle", "listening", "transcribing", "error:" }[std::to_underlying(s.phase)] + s.message;
            if (std::exchange(before, phase) != phase) note(phase);
        }));
        connections.push_back(dictation->audio.connect([this](const AudioBlock & b) { samples += b.pcm.size(); }));
        connections.push_back(dictation->cue.connect([this](Cue c) { note(std::array{ "(start)", "(stop)", "(done)", "(cancel)", "(error)" }[std::to_underlying(c)]); }));
        connections.push_back(dictation->finished.connect([this](const DictationResult & r) {
            result = r;
            note(std::array{ "nothing", "text", "taken", "cancelled", "failed" }[std::to_underlying(r.outcome)]);
        }));
        CHECK(run_until([&] { return microphone.open() && (files.size() == 0 || speech.state() == Speech::State::ready); }));
    }
    void        note(std::string_view word) { log += std::format("{}{}", log.empty() ? "" : " ", word); }
    std::string take_log() { return std::exchange(log, {}); }
    void        set(Fn<void(Settings &)> change) { CHECK(settings.update(std::move(change))); }

    // The sound at the microphone. It comes faster than in reality.
    void sound(std::chrono::milliseconds time, double volume) {
        std::vector<float> part(240);
        for (int i = 0; i < time / 5ms; ++i) {
            for (size_t n = 0; n < part.size(); ++n) part[n] = static_cast<float>(volume * std::sin(0.07 * static_cast<double>(n + 240 * static_cast<size_t>(i))));
            inputs->tape->write(part);
        }
        const size_t all = samples + ms_to_samples(time / 1ms) - 640;
        if (dictation->take().listening()) CHECK(run_until([&] { return samples >= all || !dictation->take().active(); }));
    }
    void speak(std::chrono::milliseconds time = 400ms) { sound(time, 0.3); }
    void silence(std::chrono::milliseconds time) { sound(time, 0.0005); }

    // The key goes down one second ago, so a test does not wait for the times of the start.
    void press(bool hands_free = false) {
        if (microphone.open()) silence(20ms);  // The microphone hears the room before the key press.
        dictation->start(hands_free, Clock::now() - 1s);
    }
    void release() { dictation->stop(Clock::now()); }
    bool ends(double seconds = 2) {
        return run_until([&] { return !dictation->take().active(); }, seconds);
    }
    // A whole dictation. Returns what the app in front shows after it.
    std::string dictate(std::string_view words, bool goes_on = false) {
        if (!goes_on) ++activity;  // The user clicked or typed something before.
        brain.set(words);
        press();
        speak();
        release();
        CHECK(ends());
        wait(20ms);
        return host.got;
    }
    std::vector<Entry> entries() {
        snapshot = *history.open();
        return snapshot.find("", 100);
    }
    History snapshot;
};

}  // namespace

TEST("dictation: from the key to the history") {
    DictationTest t;
    t.focus->texts["AXValue"] = u"Dear Anna,";
    t.focus->at               = 10;
    brain.set("the ship is ready");
    t.press();
    CHECK(t.dictation->take().listening() && t.dictation->status().app == "com.apple.Notes" && t.dictation->busy());
    t.speak();
    CHECK(t.dictation->take().heard);
    const auto released = Clock::now();
    t.release();
    CHECK(t.ends());
    CHECK(Clock::now() - released >= 160ms && Clock::now() - released < 300ms);
    CHECK(run_until([&] { return !t.host.got.empty(); }));
    CHECK_EQ(t.host.got, " the ship is ready");
    CHECK_EQ(t.take_log(), "listening (start) transcribing (stop) (done) idle text");
    CHECK(t.result.release_to_paste_ms >= 160 && t.result.release_to_paste_ms < 300 && brain.runs == 1);

    const auto e = t.entries();
    CHECK_EQ(e.size(), 1u);
    CHECK(e[0].id == t.result.history_id && e[0].text == " the ship is ready" && e[0].raw == "the ship is ready" && e[0].app == "com.apple.Notes" && e[0].model == kMain);
    CHECK(e[0].audio_ms >= 1000 && e[0].audio_ms < 5000 && e[0].asr_ms == 5 && e[0].audio.empty());
    CHECK_EQ(t.dictation->last_text(), " the ship is ready");
    CHECK(run_until([&] { return !t.dictation->busy(); }));
    CHECK_EQ(t.clipboard.text(), "old");
}
TEST("dictation: only a touch of the key, and a silent microphone") {
    DictationTest t;
    const auto    now = Clock::now();
    t.dictation->start(false, now - 100ms);
    t.dictation->stop(now);
    CHECK_EQ(t.take_log(), "listening idle nothing");
    t.sound(20ms, 0);
    t.dictation->start(false, now - 1s);
    t.sound(400ms, 0);
    t.release();
    CHECK(t.ends());
    CHECK_EQ(t.take_log(), "listening (start) transcribing (cancel) idle nothing");
    // The user spoke before the press, for example in a call. That is not a dictation yet.
    t.speak(300ms);
    t.dictation->start(false, Clock::now());
    CHECK(!t.dictation->take().heard);
    t.speak(100ms);
    CHECK(t.dictation->take().heard);
    t.dictation->cancel();
    t.take_log();
    // Sound, but no words.
    t.press();
    t.sound(400ms, 0.004);
    t.release();
    CHECK(t.ends());
    CHECK_EQ(t.take_log(), "listening (start) transcribing (stop) (cancel) idle nothing");
    CHECK(t.host.got.empty() && t.entries().empty());
}

TEST("dictation: hands-free, live words, and the stop phrase") {
    DictationTest t;
    t.set([](Settings & s) { s.stop_phrase_enabled = true; });
    const auto live = [&](std::string_view words) {
        brain.write(words);
        t.speak(40ms);
        return run_until([&] { return t.dictation->status().live_text == words; });
    };
    brain.set("Ship it, stop dictation.");
    t.dictation->toggle();
    CHECK(t.dictation->take().listening() && t.dictation->take().hands_free);
    t.speak();
    CHECK(live("ship it stop") && live("ship it stop dictation") && t.dictation->take().listening());
    t.silence(500ms);
    CHECK(run_until([&] { return !t.host.got.empty(); }));
    CHECK_EQ(t.host.got, "Ship it");
    CHECK_EQ(t.take_log(), "listening (start) transcribing (stop) (done) idle text");

    // The phrase belongs only to a hands-free dictation.
    t.host.got.clear(), ++t.activity;
    t.press();
    t.speak();
    CHECK(live("stop dictation") && live("stop dictation now") && live("stop dictation"));
    t.silence(500ms);
    CHECK(t.dictation->take().listening());
    t.dictation->keep_recording();
    CHECK(t.dictation->status().hands_free);
    t.dictation->toggle();
    CHECK(t.ends() && run_until([&] { return !t.host.got.empty(); }));
    CHECK_EQ(t.host.got, "Ship it, stop dictation.");
}
TEST("dictation: the end of a hands-free recording at once") {
    DictationTest t;
    t.set([](Settings & s) { s.toggle_stop_immediately = true, s.streaming = true, s.live_preview = false; });
    brain.set("now");
    t.press(true);
    t.speak();
    CHECK(t.dictation->status().live_text.empty());
    const auto released = Clock::now();
    t.release();
    CHECK(t.ends() && Clock::now() - released < 120ms);
    wait(20ms);
    CHECK(t.host.got == "Streamed now" && brain.runs == 0);
}
TEST("dictation: the last word ends after the release") {
    DictationTest t;
    int           runs = 0;  // At the end of the recording.
    const auto    _    = t.dictation->cue.connect([&](Cue c) {
        const std::lock_guard g(brain.lock);
        if (c == Cue::stop) runs = brain.runs;
    });
    brain.set("the last");
    t.press();
    t.speak();
    t.release();
    CHECK(run_until([&] { return brain.runs == 1; }));
    brain.set("the last word");
    t.speak(80ms), t.silence(60ms);
    CHECK(t.ends());
    CHECK(runs == 2 && brain.runs == 2);  // The model heard the last word before the end of the tail.
    CHECK_EQ(t.result.text, "The last word");
}
TEST("dictation: a second press in the tail continues the recording") {
    DictationTest t;
    brain.set("one two");
    t.press();
    t.speak();
    t.release();
    CHECK(t.dictation->status().phase == DictationStatus::Phase::transcribing);
    t.dictation->start(false, Clock::now());
    CHECK(t.dictation->take().listening());
    wait(250ms);
    t.speak();
    t.release();
    CHECK(t.ends());
    CHECK_EQ(t.take_log(), "listening (start) transcribing listening transcribing (stop) (done) idle text");
    CHECK(t.entries()[0].audio_ms >= 1200);
}

TEST("dictation: the user speaks again before the text is there") {
    DictationTest t;
    const auto    say = [&](std::string_view words) {  // The model needs 300 ms.
        brain.set(words), brain.slow_ms = 300;
        t.press();
        t.speak();
        t.release();
        CHECK(run_until([&] { return t.dictation->take().finishing(); }));
    };
    t.focus->texts["AXValue"] = u"Dear Anna,";
    t.focus->at               = 10;
    say("the first part");
    t.press();
    CHECK(t.dictation->take().listening() && t.dictation->busy() && t.host.got.empty());
    t.speak();
    CHECK(run_until([&] { return !t.host.got.empty(); }));  // The text comes during the next recording, and that one goes on.
    CHECK(t.dictation->take().listening() && t.result.text == " the first part");
    CHECK_EQ(t.take_log(), "listening (start) transcribing (stop) listening (start) text");
    brain.set("Second part.");
    t.release();
    CHECK(t.ends());
    wait(20ms);
    CHECK_EQ(t.host.got, " the first part Second part.");
    CHECK_EQ(t.take_log(), "transcribing (stop) (done) idle text");
    CHECK(t.entries().size() == 2 && t.entries()[0].text == " Second part.");
    CHECK(run_until([&] { return !t.dictation->busy(); }));
    CHECK_EQ(t.clipboard.text(), "old");

    // The next recording is only a touch, or the user cancels it. The text before it still comes.
    t.host.got.clear(), ++t.activity, t.take_log();
    say("one");
    t.dictation->start(false, Clock::now() - 100ms);
    t.release();
    CHECK(t.dictation->take().finishing() && t.dictation->status().phase == DictationStatus::Phase::transcribing);
    t.press();
    t.speak();
    t.dictation->cancel();
    CHECK(t.dictation->take().finishing());
    CHECK(t.ends());
    wait(20ms);
    CHECK_EQ(t.host.got, " one");
    CHECK_EQ(t.take_log(), "listening (start) transcribing (stop) listening transcribing nothing listening (start) (cancel) transcribing cancelled (done) idle text");

    // Three recordings, and the second one is slow after the model. The order stays.
    t.host.got.clear(), ++t.activity;
    t.set([](Settings & s) { s.dictation_transform = "slow"; });
    int runs = 0;
    t.dictation->run_script = [&](std::string, std::string text, const TextTarget &) -> Task<std::string> {
        if (++runs == 2) co_await sleep(900ms);
        co_return text;
    };
    brain.by_length = { { 0, "a." }, { ms_to_samples(2'500), "b." }, { ms_to_samples(3'500), "c." } };
    for (const int seconds : { 1, 3, 4 }) {
        t.press();
        for (int i = 0; i < 2 * seconds; ++i) t.speak(500ms);
        t.release();
        CHECK(run_until([&] { return t.dictation->take().finishing(); }));
    }
    CHECK(run_until([&] { return !t.dictation->busy(); }, 5));
    CHECK_EQ(t.host.got, " a. B. C.");
}
TEST("dictation: the next recording has nothing of the one before it") {
    DictationTest t;
    const auto    before_the_key = [&] {  // How many samples a recording has at its start.
        const size_t before = t.samples;
        t.dictation->start(false, Clock::now());
        return t.samples - before;
    };
    t.silence(300ms);
    CHECK(before_the_key() > ms_to_samples(200));
    t.release();  // Only a touch of the key. The user can speak already.
    CHECK(before_the_key() > ms_to_samples(200));
    t.dictation->cancel();
    // The text came at once, and the user presses the key again.
    CHECK_EQ(t.dictate("one"), "One");
    CHECK(before_the_key() < ms_to_samples(30));
    t.dictation->cancel();

    // The recording has two parts, and the model is slow. The text of the first part comes after the next press.
    const auto say = [&] {
        t.take_log(), t.host.got.clear(), ++t.activity;
        brain.set("old words"), brain.slow_ms = 250;
        t.press();
        CHECK(run_until([&] { return t.microphone.open(); }));
        for (int i = 0; i < 13; ++i) t.sound(1000ms, 0.3);
        t.silence(900ms), t.speak();
        t.release();
        CHECK(run_until([&] { return t.dictation->take().finishing(); }));
    };
    say();
    t.press(true);
    bool mixed = false;
    CHECK(run_until([&] {
        mixed |= t.dictation->status().live_text.contains("old");
        return !t.host.got.empty();
    }));
    CHECK(!mixed && t.dictation->take().listening() && t.host.got.starts_with("Old words"));
    t.dictation->cancel();

    // The next press fails at once.
    t.set([](Settings & s) { s.keep_mic_open = false; });
    CHECK(run_until([&] { return !t.microphone.open(); }));
    say();
    CHECK(run_until([&] { return !t.microphone.open(); }));
    t.access = Access::denied;
    t.dictation->start(false, Clock::now());
    CHECK_EQ(t.dictation->status().message, "Microphone denied");
    CHECK(run_until([&] { return !t.host.got.empty(); }));
}
TEST("dictation: the order after an error in the middle") {
    DictationTest t;
    t.host.delay = 150ms;  // The app reads the clipboard late, and the two texts are ready at the same time.
    t.set([](Settings & s) { s.dictation_transform = "slow"; });
    Later<bool> go;
    int         runs = 0;
    t.dictation->run_script = [&](std::string, std::string text, const TextTarget &) -> Task<std::string> {
        if (++runs == 1) co_await go;
        co_return text;
    };
    const auto say = [&](std::string_view words) {
        brain.set(words);
        t.press();
        t.speak();
        t.release();
        CHECK(run_until([&] { return t.dictation->take().finishing(); }));
    };
    say("first.");
    CHECK(run_until([&] { return runs == 1; }));
    brain.slow_ms = 200, brain.fails = 2;
    say("second.");
    t.press();
    t.speak();
    CHECK(run_until([&] { return t.result.outcome == DictationResult::Outcome::failed; }));
    brain.set("third."), brain.slow_ms = 0;
    t.release();
    CHECK(!t.ends(0.5) && t.host.got.empty());
    go.set(true);
    CHECK(run_until([&] { return !t.dictation->busy(); }, 3));
    CHECK_EQ(t.host.got, "First. Third.");
}
TEST("dictation: an error while the user speaks again") {
    DictationTest t;
    t.set([](Settings & s) { s.save_audio = true; });
    brain.set("lost"), brain.slow_ms = 200, brain.fails = 2;  // Each piece has a second chance.
    t.press();
    t.speak();
    t.release();
    CHECK(run_until([&] { return t.dictation->take().finishing(); }));
    t.press();
    t.speak();
    CHECK(run_until([&] { return t.result.outcome == DictationResult::Outcome::failed; }));
    CHECK(t.dictation->take().listening() && t.dictation->status().message == "Last dictation failed");
    CHECK(t.entries().size() == 1 && !t.entries()[0].audio.empty());  // "Transcribe again" can make the text from it.
    brain.set("still here"), brain.slow_ms = 0;
    t.release();
    CHECK(t.ends());
    wait(20ms);
    CHECK_EQ(t.host.got, "Still here");

    // The words are a command that fails.
    brain.set("scratch that"), brain.slow_ms = 200;
    t.press();
    t.speak();
    t.release();
    CHECK(run_until([&] { return t.dictation->take().finishing(); }));
    t.host.trusted = false;
    t.press();
    t.speak();
    CHECK(run_until([&] { return t.dictation->status().message == "Undo failed"; }));
    CHECK(t.dictation->take().listening());
}

TEST("dictation: cancel") {
    DictationTest t;
    t.set([](Settings & s) { s.keep_cancelled_words = true; });
    brain.set("never");
    t.press();
    t.speak();
    brain.write("live words");
    t.speak(40ms);
    CHECK(run_until([&] { return t.dictation->status().live_text == "live words"; }));
    t.dictation->cancel();
    CHECK_EQ(t.take_log(), "listening (start) (cancel) idle cancelled");
    auto e = t.entries();
    CHECK(e.size() == 1 && e[0].text.empty() && e[0].raw == "live words" && e[0].app == "com.apple.Notes" && e[0].model == kMain);
    t.dictation->cancel();
    CHECK(t.take_log().empty());

    // While the model works. Nobody hears a cancel sound for a recording without a start sound.
    brain.slow_ms = 400;
    t.dictation->start(false, Clock::now() - 200ms);
    t.sound(100ms, 0.3);
    t.release();
    CHECK(run_until([&] { return t.dictation->take().phase == Phase::finishing; }));
    t.dictation->cancel();
    CHECK(!t.dictation->take().active());
    wait(500ms);
    CHECK(brain.runs == 0 && t.host.got.empty() && t.entries().size() == 1);
    // The model is free again.
    brain.slow_ms = 0;
    CHECK_EQ(t.dictate("again"), "Again");

    // The app in front did not answer yet, and the user goes to another app.
    t.slow_app = 50ms;
    t.press();
    t.dictation->cancel();
    t.host.select("com.example.other");
    wait(100ms);
    CHECK(!t.dictation->take().active() && t.dictation->status().app.empty());
}
TEST("dictation: a long recording asks before the key for cancel discards it") {
    DictationTest t;
    t.dictation->asks_after = 1100ms;  // A press of the test is one second old.
    brain.set("many words");
    t.press();
    CHECK(!t.dictation->take().asks);
    t.speak();
    wait(150ms);
    CHECK(t.dictation->take().asks);
    t.dictation->ask_to_cancel();
    CHECK(!t.dictation->take().asks && t.dictation->take().listening());
    t.speak();
    CHECK_EQ(t.dictation->status().message, "Press again to discard this dictation");
    t.release();
    CHECK(t.dictation->status().message.empty() && t.ends());
    CHECK_EQ(t.result.text, "Many words");
    t.take_log();

    t.press(true);
    t.speak();
    wait(150ms);
    t.dictation->ask_to_cancel();
    t.dictation->cancel();
    CHECK(t.take_log().ends_with("cancelled") && t.dictation->status().message.empty() && t.entries().size() == 1);
}
TEST("dictation: an app that answers after the recording") {
    DictationTest t;
    t.set([](Settings & s) { s.toggle_stop_immediately = true; });
    t.focus->texts["AXValue"] = u"We build DotScope";
    t.slow_app                = 100ms;
    brain.set("it works"), brain.slow_ms = 200;
    t.press(true);
    t.speak(), t.silence(400ms);  // The model starts in this pause.
    t.release();
    CHECK(t.ends() && run_until([&] { return !t.host.got.empty(); }));
    CHECK_EQ(t.host.got, " it works");
}
TEST("dictation: errors") {
    DictationTest t;
    const auto    dictate = [&] {
        t.press();
        t.speak();
        t.release();
        CHECK(t.ends());
        return t.take_log();
    };
    brain.set("words"), brain.fails = 2;
    CHECK_EQ(dictate(), "listening (start) transcribing (stop) (error) error:Transcription failed failed");
    CHECK(brain.fails == 0 && t.entries().empty());  // The second try failed too. The user does not save recordings.
    CHECK(run_until([&] { return t.dictation->status().phase == DictationStatus::Phase::idle; }, 2));
    CHECK_EQ(t.take_log(), "idle");
    t.host.trusted = false;
    CHECK_EQ(dictate(), "listening (start) transcribing (stop) (error) error:Copied (allow Cex in Privacy & Security) text");
    CHECK_EQ(clipboard::text(), "Words");
    t.dictation->cancel();
    CHECK_EQ(t.take_log(), "idle");

    // The microphone.
    t.set([](Settings & s) { s.keep_mic_open = false; });
    CHECK(run_until([&] { return !t.microphone.open(); }));
    const auto press = [&] {
        t.press();
        return t.take_log();
    };
    t.access = Access::denied;
    CHECK_EQ(press(), "(error) error:Microphone denied failed");
    t.access = Access::unknown;
    CHECK_EQ(press(), "ask (error) error:Allow microphone access failed");
    t.access = Access::granted, t.inputs->works = false;
    CHECK_EQ(press(), "listening");
    CHECK(t.ends());
    CHECK(t.take_log().ends_with("(error) error:No microphone input failed"));
}
TEST("dictation: an error does not lose the words") {
    DictationTest t;
    t.set([](Settings & s) { s.save_audio = true; });
    brain.fails = 1;
    CHECK_EQ(t.dictate("a second try"), "A second try");
    CHECK(run_until([&] { return !t.dictation->busy(); }) && t.entries().size() == 1);

    // The first part has text, and the second one has none. "Transcribe again" uses the recording of both.
    t.host.got.clear();
    brain.set("the first part");
    t.press();
    for (int i = 0; i < 13; ++i) t.sound(1000ms, 0.3);
    t.silence(900ms);
    CHECK(run_until([] { return brain.runs == 4; }));  // At the start of the pause, and after it.
    brain.set("never"), brain.fails = 2;
    t.speak();
    t.release();
    CHECK(t.ends() && t.host.got.empty() && t.result.outcome == DictationResult::Outcome::failed);
    CHECK(run_until([&] { return !t.dictation->busy(); }));
    auto e = t.entries();
    if (!CHECK(e.size() == 2 && e[0].text.empty() && e[0].raw == "the first part" && !e[0].audio.empty() && e[0].audio_ms > 13'000)) return;
    Retranscriber again(t.settings, t.history, t.speech, t.keeper, *t.dictation);
    brain.set("all words");
    bool done = false;
    start([](Retranscriber & r, bool & out) -> Task<> { out = (co_await r.run(2)).has_value(); }(again, done));
    CHECK(run_until([&] { return done; }));
    e = t.entries();
    CHECK(e[0].text.starts_with("All words") && e[0].raw.starts_with("all words"));

    // A script that does not end.
    t.set([](Settings & s) { s.dictation_transform = "waits", s.save_audio = false; });
    t.dictation->run_script   = [](std::string, std::string text, const TextTarget &) -> Task<std::string> {
        co_await sleep(1500ms);
        co_return text + " too late";
    };
    t.dictation->script_limit = 100ms;
    CHECK_EQ(t.dictate("without the script"), "Without the script");
    wait(1600ms);
    CHECK_EQ(t.host.got, "Without the script");
}
TEST("dictation: without a model") {
    DictationTest t({});
    t.press();
    CHECK(!t.dictation->take().active());  // The user knows it before the first word.
    CHECK_EQ(t.take_log(), "(error) error:No speech model installed failed");

    DictationTest u;
    brain.broken = true;
    u.set([](Settings & s) { s.compute_device = Device::cpu; });  // The old model still works.
    CHECK(run_until([&] { return u.dictation->status().message == "Model load failed"; }));
    CHECK_EQ(u.take_log(), "(error) error:Model load failed");
    CHECK_EQ(u.dictate("old model"), "Old model");
    u.speech.unload();
    u.speech.load({ .path = "x" });
    CHECK(run_until([&] { return u.speech.state() == Speech::State::failed; }));
    u.take_log();
    // The next dictation tries again.
    brain.broken = false;
    CHECK_EQ(u.dictate("now", true), "Old model now");
}

TEST("dictation: commands and hooks") {
    DictationTest t;
    CHECK_EQ(t.dictate("scratch that"), "<undo>");
    CHECK_EQ(t.take_log(), "listening (start) transcribing (stop) (done) idle nothing");
    CHECK(t.entries().empty());

    std::string taken;
    t.dictation->take_text = [&](const std::string & text) { return taken = text, true; };
    CHECK_EQ(t.dictate("an answer"), "<undo>");
    CHECK(taken == "An answer" && t.entries().empty() && t.take_log().ends_with("(done) idle taken"));
    t.dictation->take_text = {};

    std::string scripts;
    t.set([](Settings & s) { s.dictation_transform = "shout", s.clipboard_phrase_enabled = true; });
    t.dictation->prepare_script = [&](const std::string & script) { scripts += script + " "; };
    t.dictation->run_script     = [&](std::string script, std::string text, const TextTarget & place) -> Task<std::string> {
        scripts += std::format("{}({}) in {}", script, text, place.bundle_id);
        co_await sleep(10ms);
        co_return text + " now";
    };
    t.host.got.clear();
    CHECK(run_until([&] { return !t.paster.busy(); }));
    CHECK_EQ(t.dictate("say paste clipboard"), "Say \"old\" now");
    CHECK_EQ(scripts, "shout shout(Say paste clipboard) in com.apple.Notes");
    CHECK_EQ(t.entries()[0].text, "Say paste clipboard now");  // The text of the script, but not the clipboard.

    // The next dictation continues the sentence, but not after a key of the user.
    t.set([](Settings & s) { s.dictation_transform = "none"; });
    t.host.got.clear();
    CHECK_EQ(t.dictate("and more", true), " and more");
    CHECK_EQ(t.dictate("and more"), " and moreAnd more");

    // A script can throw the text away.
    t.set([](Settings & s) { s.dictation_transform = "nothing"; });
    t.dictation->run_script = [](std::string, std::string, const TextTarget &) -> Task<std::string> { co_return ""; };
    const auto before = t.entries().size();
    t.host.got.clear(), t.take_log();
    CHECK_EQ(t.dictate("and more"), "");
    CHECK_EQ(t.take_log(), "listening (start) transcribing (stop) (cancel) idle nothing");
    CHECK_EQ(t.entries().size(), before);

    // The start sound waits after ⌥ alone, because that can be the start of another shortcut. A shortcut with a key is clear.
    for (const bool only : { true, false }) {
        t.dictation->only_modifiers = [=] { return only; };
        t.take_log();
        t.dictation->start(false, Clock::now());
        CHECK_EQ(run_until([&] { return t.log.contains("(start)"); }, 0.2), !only);
        t.dictation->cancel();
    }
}

TEST("dictation: the user changes the app") {
    DictationTest t;
    brain.set("hello");
    const auto dictate = [&](Fn<void()> during) {
        t.host.got.clear();
        t.host.select("com.apple.Notes");
        ++t.activity;
        t.press();
        t.speak();
        during();
        t.release();
        CHECK(t.ends() && run_until([&] { return !t.host.got.empty(); }));
        return t.entries()[0].app;
    };
    CHECK_EQ(dictate([&] { t.host.select("com.example.other"); }), "com.example.other");
    CHECK(t.host.app.bundle_id == "com.example.other");
    t.set([](Settings & s) { s.return_to_app = true; });
    CHECK_EQ(dictate([&] { t.host.select("com.example.other"); }), "com.apple.Notes");
    CHECK(t.host.app.bundle_id == "com.apple.Notes" && t.host.got == "Hello");
    // The text waits until its app is in front. A touch of the key in this time is another dictation.
    dictate([&] { t.host.select("com.example.other"), t.host.got.clear(); });
    t.host.got.clear(), ++t.activity;
    t.press();
    t.speak();
    t.host.select("com.example.other");
    t.release();
    CHECK(t.ends() && t.host.got.empty());
    t.dictation->start(false, Clock::now());
    t.dictation->cancel();
    CHECK(run_until([&] { return t.host.got == "Hello"; }, 0.5));

    // A click on a text field moves the caret. A click on something else is not for the dictation.
    int elsewhere = 0;
    t.focus->texts["AXRole"] = u"AXTextArea", t.focus->texts["AXValue"] = u"I said";
    CHECK_EQ(dictate([&] {
        t.focus->texts["AXValue"] = u"See (";
        t.dictation->clicked([&] { ++elsewhere; });
        wait(60ms);
    }), "com.apple.Notes");
    CHECK(t.host.got == "Hello" && elsewhere == 0);
    t.focus->texts["AXRole"] = u"AXButton";
    dictate([&] {
        t.dictation->clicked([&] { ++elsewhere; });
        t.dictation->clicked({});
        wait(60ms);
    });
    CHECK(elsewhere == 1);
}
TEST("dictation: a mode for a page, and Return after the paste") {
    DictationTest t;
    t.set([](Settings & s) {
        s.dictation_modes.push_back({ .id = "chat", .name = "Chat", .hosts = { "chat.example.com" }, .style = Style::casual, .send = true });
        s.auto_submit_apps.clear();
    });
    auto window = std::make_shared<FakeElement>();
    window->texts["AXRole"]     = u"AXWindow";
    window->texts["AXDocument"] = u"https://chat.example.com/room";
    t.focus->texts["AXRole"]    = u"AXTextArea";
    t.focus->elements["AXWindow"] = t.focus->elements["AXParent"] = window;
    CHECK_EQ(t.dictate("Hello there."), "hello there");
    CHECK(t.dictation->take().return_waits && t.dictation->busy());
    CHECK(run_until([&] { return !t.dictation->take().return_waits; }, 1));
    CHECK_EQ(t.host.got, "hello there<return>");

    // The next text is a new message.
    t.host.got.clear();
    CHECK_EQ(t.dictate("Next."), "next");
    t.dictation->typed();
    CHECK(!t.dictation->take().return_waits);
    const_cast<FakeElement &>(*t.focus->elements["AXWindow"]).texts["AXDocument"] = u"https://example.com/";
    t.host.got.clear();
    CHECK_EQ(t.dictate("Hello there."), "Hello there.");
    CHECK(!t.dictation->take().return_waits);
}
TEST("dictation: the words on the screen, the language, and other audio") {
    DictationTest t;
    t.set([](Settings & s) { s.model_lang = "de", s.vocabulary = { { .term = "Kubernetes" } }, s.while_dictating_media = OtherAudio::mute; });
    t.focus->texts["AXValue"] = u"We build DotScope";
    CHECK_EQ(t.dictate("dot scope works"), " DotScope works");
    const auto has = [](std::string_view word) { return std::ranges::contains(brain.options.vocabulary, word, &SpeechTerm::text); };
    CHECK(has("Kubernetes") && has("DotScope") && brain.options.language == "en");  // The model knows only English.
    CHECK(run_until([&] { return t.other_audio_log.is("mute unmute"); }));
}

TEST("dictation: the recordings") {
    DictationTest t;
    const auto    file = [&] {  // A change of an old entry writes a new file. A new entry does not.
        struct stat s{};
        return ::stat(t.history.path().c_str(), &s) == 0 ? s.st_ino : 0;
    };
    CHECK_EQ(t.dictation->keep_original_sound(true).error().message, "recording history disabled");
    t.dictate("zero");
    const auto first = file();
    t.set([](Settings & s) { s.save_audio = true; });
    t.dictate("one");
    CHECK(run_until([&] { return !t.dictation->busy(); }));
    auto e = t.entries();
    CHECK(!e[0].audio.empty() && int64_t(e[0].audio_bytes) == file_info(t.history.recording(e[0]))->size && e[1].audio.empty());
    const auto length = samples_to_ms(read_audio(t.history.recording(e[0])).value_or(std::vector<float>{}).size());
    CHECK(length >= 400 && length < 700);

    CHECK(t.dictation->keep_original_sound(true));
    for (const bool original : { true, false }) {
        t.dictate("two");
        CHECK(run_until([&] { return !t.dictation->busy(); }));
        e = t.entries();
        const auto bytes = static_cast<double>(e[0].audio_bytes) / static_cast<double>(e[1].audio_bytes);
        CHECK(original ? bytes > 2 : bytes < 0.5);
        CHECK_EQ(e[0].text, "Two");
    }
    CHECK(file() == first);

    // No entry names a file that is not there.
    CHECK(remove_tree(t.dir / "recordings") && write_file(t.dir / "recordings", "not a folder"));
    t.dictate("three");
    CHECK(run_until([&] { return !t.dictation->busy(); }));
    e = t.entries();
    CHECK(e[0].text == "Three" && e[0].audio.empty() && e[0].audio_bytes == 0 && !e[1].audio.empty());
}
TEST("dictation: transcribe a recording again") {
    DictationTest t;
    Retranscriber again(t.settings, t.history, t.speech, t.keeper, *t.dictation);
    const auto    run = [&](int64_t id, Fn<void()> during = {}) {
        std::optional<std::string> answer;
        start([](Retranscriber & r, int64_t i, std::optional<std::string> & out) -> Task<> {
            const auto done = co_await r.run(i);
            out = done ? std::format("{} {}", done->ms, done->text) : done.error().message;
        }(again, id, answer));
        if (during) during();
        CHECK(run_until([&] { return answer.has_value(); }));
        return *answer;
    };
    t.dictate("without sound");
    CHECK_EQ(run(1), "no audio archived for #1");
    CHECK_EQ(run(7), "not found");
    t.set([](Settings & s) { s.save_audio = true; });
    t.dictate("first");
    CHECK(run_until([&] { return !t.dictation->busy(); }));
    brain.set("second");
    CHECK_EQ(run(2), "5 Second");
    auto e = t.entries();
    CHECK(e[0].text == "Second" && e[0].raw == "second" && e[0].can_undo() && !again.busy());

    brain.slow_ms = 300;
    CHECK_EQ(run(2, [&] {
        CHECK(again.busy());
        CHECK_EQ(run(2), "busy or model unavailable");
        wait(50ms);
        t.press();
    }), "asr: interrupted by dictation");
    CHECK_EQ(run(2), "busy or model unavailable");
    t.dictation->cancel();
    brain.slow_ms = 0, brain.fails = 2;
    CHECK_EQ(run(2), "asr: the engine is broken");
    CHECK(write_file(t.history.recording(e[0]), "RIFF"));
    CHECK_EQ(run(2), "failed to decode archived wav");
    CHECK(!again.busy());
}
TEST("dictation: learns from a correction") {
    DictationTest t;
    std::vector<Correction> found;
    const auto              _ = t.dictation->corrected.connect([&](const Correction & c) { found.push_back(c); });
    t.dictate("we use blood hacks here");
    t.focus->texts["AXValue"] = u"We use Blood Hex here";
    t.focus->at               = 5;
    CHECK(run_until([&] { return !found.empty(); }, 6));
    CHECK(found == std::vector<Correction>{ { "blood hacks", "Blood Hex" } });
}

TEST("models: the live words of a second model, and an idle app") {
    DictationTest t({ kMain, kOther });
    const auto    model = [&](const Speech & s) { return file_name(s.model().path); };
    CHECK(model(t.speech) == kMain && t.keeper.live(false) == &t.speech && t.keeper.file() == kMain);
    // The new model does not start, so the old one still works. The user tries again.
    brain.broken = true;
    t.set([&](Settings & s) { s.model_path = t.dir / std::format("models/{}", kOther); });
    CHECK(run_until([&] { return t.speech.error() == "a bad file"; }) && t.speech.state() == Speech::State::ready && model(t.speech) == kMain);
    brain.broken = false;
    t.keeper.load();
    CHECK(run_until([&] { return model(t.speech) == kOther; }) && t.speech.error().empty());
    CHECK(!t.keeper.live(false));  // Without a choice of the user, a second model is too much.
    t.set([](Settings & s) { s.live_preview = true; });
    Speech * const second = t.keeper.live(false);
    CHECK(second && second != &t.speech && run_until([&] { return second->state() == Speech::State::ready && model(*second) == kMain; }));
    brain.write("live");
    t.set([](Settings & s) { s.dictation_modes.push_back({ .id = "notes", .name = "Notes", .apps = { "Notes" }, .language = "fr" }); });
    CHECK_EQ(t.dictate("final"), "Final");
    CHECK(brain.options.language == "fr" && t.keeper.options().language.empty() && t.dictation->status().live_text.empty());
    CHECK(brain.live_language == "en" && t.keeper.draft_language("fr") == "en");  // The second model has its own names for the languages.

    t.set([](Settings & s) { s.hud_visible = false; });
    CHECK(!t.keeper.live(false) && second->state() == Speech::State::empty);
    t.set([](Settings & s) { s.stop_phrase_enabled = true; });
    CHECK(!t.keeper.live(false) && t.keeper.live(true) == second && run_until([&] { return second->state() == Speech::State::ready; }));

    // The models leave the memory, but not during a dictation. The next one loads them again.
    brain.set("after a rest");
    t.press();
    t.set([](Settings & s) { s.unload_idle = true, s.unload_idle_minutes = 0; });
    CHECK(!run_until([&] { return t.keeper.resting(); }, 0.1));
    t.dictation->cancel();
    CHECK(run_until([&] { return t.keeper.resting(); }) && t.speech.state() == Speech::State::empty && second->state() == Speech::State::empty);
    t.set([](Settings & s) { s.haptics = false; });
    CHECK(t.keeper.resting());
    t.host.got.clear();
    CHECK_EQ(t.dictate("after a rest"), "After a rest");
    CHECK(run_until([&] { return t.keeper.resting(); }));
    CHECK(remove_file(t.models.selected()->path));
    t.models.refresh();
    CHECK(t.speech.state() != Speech::State::ready);
}

}  // namespace cex
