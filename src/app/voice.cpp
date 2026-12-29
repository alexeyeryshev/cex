// From the key to the text: the dictation, the models, the files, and all shortcuts.
#include "app.hpp"

namespace cex {

void App::connect_voice() {
    when(dictation_.changed, [this](const DictationStatus & s) { hud_.show(s); });
    when(dictation_.audio, [this](const AudioBlock & b) { hud_.level(b); });
    when(dictation_.cue, [this](Cue c) { hud_.tap(c); });
    when(dictation_.finished, [this](const DictationResult & r) { end_dictation(r); });
    when(dictation_.corrected, [this](const Correction & c) { correction_ = c, window_.refresh(); });
    when(hud_.cancel, [this] { dictation_.cancel(); });
    when(hud_.lock, [this] { dictation_.keep_recording(); });
    when(hud_.finish, [this] { dictation_.stop(Clock::now()); });

    // A dictation goes first: the files and the meetings wait for it.
    when(dictation_.take_changed, [this] {
        const Take take = dictation_.take();
        files_.pause(take.active());
        meetings_.dictation(take.active(), take.phase == Take::Phase::listening || take.phase == Take::Phase::tail);
    });
    when(files_.changed, [this] {
        if (files_.working()) return;
        files_model_.reset();
        updater_.work_ended();
    });
    when(files_.note, [this](const std::string & text) {
        if (window_.tab() != Tab::history) window_.say(text);  // The History page shows it in its own place.
    });
    when(meetings_.changed, [this] {
        if (!meetings_.current()) meeting_model_.reset(), updater_.work_ended();
        else if (!meeting_model_) meeting_model_ = keeper_.use();
    });

    dictation_.prepare_script = [this](const std::string & chain) { scripts_.prepare(chain); };
    dictation_.run_script     = [this](std::string chain, std::string text, const TextTarget & place) {
        return scripts_.transform(std::move(chain), std::move(text), { .application = place.bundle_id, .browser_host = host_of(place.host), .browser_url = place.host });
    };

    when(speech_.changed, [this] { window_.refresh(), guide_.refresh(); });
    when(cleanup_.changed, [this] { window_.refresh(); });
    when(models_.downloaded, [this](const std::string & id) {
        const auto offer = std::ranges::find(Models::offers(), id, &ModelOffer::id);
        window_.say(offer == Models::offers().end() ? "Smart Cleanup installed" : std::format("Downloaded {}", offer->name));
    });
    when(microphone_.devices_changed, [this] { window_.refresh(); });
}

void App::end_dictation(const DictationResult & r) {
    if (r.outcome == DictationResult::Outcome::text) picker_.remember(r.text);
    if (Clock::now() - pruned_ > 1h) prune_history();
    updater_.work_ended();
}

std::shared_ptr<void> App::listen(std::function<void(const AudioBlock &)> f) {
    auto listener = microphone_.listen(0ms, std::move(f));
    return listener ? std::shared_ptr<void>(std::move(*listener)) : nullptr;
}

Task<> App::transcribe_again(int64_t id, std::function<void(Result<uint32_t> ms)> done) {
    const auto r = co_await again_.run(id);
    done(r.transform([](const Retranscriber::Done & d) { return d.ms; }));
}

// --- Shortcuts -------------------------------------------------------------------------------------------------

void App::connect_shortcuts() {
    const auto configure = [this] {
        const Settings & s = *settings_;
        std::vector      dictation{ s.hotkey };
        dictation.append_range(s.extra_dictation_hotkeys);
        shortcuts_.configure({ std::move(dictation), s.cancel_hotkey, s.cancel_any_mode, s.caps_lock_dictation, s.middle_mouse_dictation });
    };
    when(settings_.changed, [configure](const Settings &) { configure(); });
    dictation_.only_modifiers = [this] { return shortcuts_.dictation_keys().only_modifiers(); };
    shortcuts_.pointer_on_hud = [this] { return hud_.has_pointer(); };
    shortcuts_.option_in_use  = [this] { return captures_.phase() == Captures::Phase::picking; };

    links_.push_back(shortcuts_.add({ .keys   = [this] { return settings_->paste_last_hotkey; },
                                      .tapped = [this] { picker_.is_open() ? picker_.close() : void(picker_.paste_latest()); },
                                      .held   = [this] { picker_.toggle(); } }));

    const auto capture = [this](std::optional<Binding> Settings::* keys, CaptureMode mode) {
        links_.push_back(shortcuts_.add({ .keys             = [this, keys] { return (*settings_).*keys; },
                                          .pressed          = [this, mode] { captures_.start(mode); },
                                          .in_use           = [this, mode] { return mode == CaptureMode::record && captures_.hooks.recording(); },
                                          .during_dictation = mode != CaptureMode::record }));
    };
    capture(&Settings::capture_area_hotkey, CaptureMode::area);
    capture(&Settings::capture_window_hotkey, CaptureMode::window);
    capture(&Settings::capture_screen_hotkey, CaptureMode::screen);
    capture(&Settings::capture_text_hotkey, CaptureMode::text);
    capture(&Settings::capture_record_hotkey, CaptureMode::record);

    links_.push_back(shortcuts_.add({ .keys     = [this] { return settings_->capture_annotate_hotkey; },
                                      .pressed  = [this] { annotate_.key(true); },
                                      .released = [this] { annotate_.key(false); },
                                      .in_use   = [this] { return annotate_.phase() == Annotate::Phase::recording; } }));

    // The user selects an area or waits for the countdown, and another app has the keyboard.
    for (const KeyCode code : { key::escape, key::space })
        links_.push_back(shortcuts_.add({ .keys = [this, code] -> std::optional<Binding> {
                                             const auto phase = captures_.phase();
                                             const bool wants = phase == Captures::Phase::picking || (phase == Captures::Phase::countdown && code == key::escape);
                                             return wants ? std::optional(Binding{ .key = code }) : std::nullopt;
                                         },
                                          .pressed          = [this, code] { captures_.key(code, 0); },
                                          .in_use           = [] { return true; },
                                          .during_dictation = true }));
    when(captures_.changed, [this] { shortcuts_.update(); });
    when(annotate_.changed, [this] { shortcuts_.update(); });

    configure();
    start_shortcuts();
}
void App::start_shortcuts() {
    if (!options_.no_hotkey) shortcuts_.start();
}

}  // namespace cex
