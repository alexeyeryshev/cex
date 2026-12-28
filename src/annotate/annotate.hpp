// Annotate: the user speaks and draws on the live screen, and the result is a package for a coding agent.
//
//     Annotate annotate({ .settings = settings, .speech = speech, .router = router, .screen = screen, ... });
//     annotate.toggle();                 // Starts a capture, or ends it. For a menu, a button, and a command.
//     annotate.key(true);                // The shortcut goes down or up: a tap ends the capture, and a hold draws.
//     annotate.cancel();                 // Deletes the capture, also while it becomes a package.
//     s = annotate.saved.connect([&](const std::string & folder) { captures.changed(); });
//
// The capture has a movie of the screen, the voice, and the ink. After its end, the speech becomes text, key frames of the
// movie become pictures, and the package goes to the clipboard and to a session of OpenCode (delivery.hpp).
//
// Main thread only. Before the first capture and after the last step, nothing runs and no window exists.
#pragma once
#include "../audio/microphone.hpp"
#include "../paste/screen.hpp"
#include "../recording/recorder.hpp"
#include "../store/settings.hpp"
#include "../system/apps.hpp"
#include "../system/clipboard.hpp"
#include "delivery.hpp"
#include "ink_window.hpp"
#include "narration.hpp"
#include "watch.hpp"

namespace cex {

// What a capture needs from macOS. A test replaces it.
struct AnnotateSystem {
    bool                                          windows  = true;  // False: no window opens.
    RecorderSystem                                recorder = {};
    Fn<Subscription(Fn<bool(const ui::Event &)>)> user     = annotate::watch_user;  // What the user does, also in other apps.
    Fn<ui::Screen()>                              screen   = [] { return ui::screen_at(ui::screen_pointer()); };
    Fn<AppInfo()>                                 app      = front_app;
    Fn<std::vector<router::WindowInfo>()>         others   = annotate::windows_on_screen;
    Fn<Clock::time_point()>                       clock    = Clock::now;
    Fn<void(const std::string &)>                 copy     = clipboard::copy, reveal = reveal_file;
};

class Annotate : NoCopy {
  public:
    // The other parts of the app. They must live longer than this object.
    struct Parts {
        const SettingsStore &                                              settings;
        Speech &                                                           speech;
        Router &                                                           router;
        Screen &                                                           screen;
        Fn<std::string()>                                                  folder;       // For the packages.
        Fn<std::shared_ptr<void>(std::function<void(const AudioBlock &)>)> listen;       // Opens the microphone until the result is destroyed.
        Fn<std::shared_ptr<void>()>                                        use_model;    // `ModelKeeper::use`
        Fn<SpeechOptions()>                                                options;      // The language and the names of the user.
        Fn<bool()>                                                         allowed;      // `permissions.granted(Permission::screen_recording)`
        Fn<void()>                                                         ask;          // `permissions.request(Permission::screen_recording)`
        Fn<bool()>                                                         other_capture;  // A screenshot or a recording uses the screen now.
    };
    enum class Phase : uint8_t { idle, recording, finalizing, transcribing, saving };

    explicit Annotate(Parts parts, AnnotateSystem system = {});
    ~Annotate();

    // These return false if they do not fit to the phase.
    bool start();   // Also false without the permission. Then the island tells the user.
    bool finish();  // `saved` follows.
    bool cancel();
    bool toggle() { return phase_ == Phase::recording ? finish() : start(); }
    void key(bool down);

    [[nodiscard]] Phase       phase() const { return phase_; }
    [[nodiscard]] bool        busy() const { return phase_ != Phase::idle || deletes_ > 0; }  // The app must not end now.
    [[nodiscard]] int64_t     elapsed() const;  // Milliseconds since the start of the capture.
    [[nodiscard]] std::string status() const;   // For the command `capture annotate-status`.
    [[nodiscard]] annotate::Island & island() { return island_; }  // For a test without windows.

    Signal<>                    changed;  // The phase, or `busy`.
    Signal<const std::string &> saved;    // The folder of a new package.
    Signal<const std::string &> note;     // A short text for the user.

  private:
    struct Capture;
    void                      set(Phase phase);
    void                      show(std::string text, Phase phase);
    void                      report(std::string text);
    void                      close();
    void                      update_pen(const Fn<void(annotate::Pen &, int64_t now)> & change);
    void                      end(Capture & c, const Result<std::string> & text);
    Task<>                    follow(std::shared_ptr<Capture> c);
    Task<Result<std::string>> make_package(std::shared_ptr<Capture> c);

    Parts                                parts_;
    AnnotateSystem                       system_;
    annotate::Island                     island_{ system_.windows };
    annotate::Delivery                   delivery_{ parts_.router, island_ };
    ScreenRecorder                       recorder_{ std::move(system_.recorder) };
    std::shared_ptr<Capture>             capture_;
    Later<Result<>>                      movie_;  // The recorder ended.
    std::unique_ptr<annotate::InkWindow> ink_;
    Subscription                         user_;
    Phase                                phase_   = Phase::idle;
    int                                  deletes_ = 0;  // A new capture can start while the files of an old one go away.
    Clock::time_point                    toggled_;
    enum class Key : uint8_t { up, down, draws } key_ = Key::up;
    Timer                                hold_;
    std::string                          last_, last_error_;
    std::array<Subscription, 4>          links_;
    Alive                                alive_;
};
template <> inline constexpr auto kNames<Annotate::Phase> = names<Annotate::Phase>({
    { Annotate::Phase::idle, "idle" }, { Annotate::Phase::recording, "recording" }, { Annotate::Phase::finalizing, "finalizing" },
    { Annotate::Phase::transcribing, "transcribing" }, { Annotate::Phase::saving, "saving" } });

}  // namespace cex
