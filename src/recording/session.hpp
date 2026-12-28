// A screen recording with its controls, the camera, and the settings of the user.
//
//     RecordingSession recording(settings, { .new_file = [&](bool keep) { return ...; } });
//     saved = recording.saved.connect([&](const RecordedMovie & m) { ... });
//     recording.start({ .display = 1 }, true, false);
//     recording.stop();
//
// Main thread only. Nothing starts before the first recording.
#pragma once
#include "../store/settings.hpp"
#include "hud.hpp"
#include "recorder.hpp"

namespace cex {

struct RecordedMovie {
    std::string path;
};

// What a recording needs from other modules.
struct RecordingHooks {
    Fn<Result<std::string>(bool keep)>                   new_file;      // The path for a movie. Without `keep`, the file is temporary.
    Fn<bool(const RecordingTarget &, Fn<void()> closed)> open_drawing;  // The tools that draw on the screen. `closed`: the user closed them.
    Fn<void()>                                           close_drawing;
};

class RecordingSession : NoCopy {
  public:
    using State = ScreenRecorder::State;

    // A test replaces the parts of macOS, and opens no windows.
    RecordingSession(const SettingsStore & settings, RecordingHooks hooks, RecorderSystem system = {}, bool windows = true);

    // These return false if they do not fit to the state.
    bool start(const RecordingTarget & target, bool microphone, bool system_audio);
    bool pause() { return recorder_.pause(); }
    bool resume() { return recorder_.resume(); }
    bool stop() { return recorder_.stop(); }  // `saved` or `failed` follows.
    bool cancel() { return recorder_.cancel(); }

    // The two steps of `start`, with a question between them, see `RecordingSetup`: `prepare` reads the settings, the user
    // changes the controls, and `record` starts.
    RecordingControls & prepare();
    bool                record(const RecordingTarget & target);

    [[nodiscard]] State                     state() const { return recorder_.state(); }
    [[nodiscard]] std::chrono::milliseconds elapsed() const { return recorder_.elapsed(); }
    RecordingHud &                          hud() { return hud_; }

    Signal<>                      changed;  // The state.
    Signal<const RecordedMovie &> saved;
    Signal<const std::string &>   failed;  // A text for the user.

  private:
    void follow();
    void apply();

    const SettingsStore &     settings_;
    RecordingHooks            hooks_;
    RecordingControls         controls_;
    ScreenRecorder            recorder_;
    RecordingHud              hud_;
    CameraPicture             camera_;
    RecordingTarget           target_;
    bool                      draws_ = false;  // The drawing tools are open.
    std::vector<Subscription> subscriptions_;
    Alive                     alive_;
};

}  // namespace cex
