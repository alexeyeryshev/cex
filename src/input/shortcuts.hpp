// All shortcuts of the app. Main thread only.
//
//   Shortcuts shortcuts(event_tap, dictation);
//   shortcuts.configure({ .dictation = { settings->hotkey }, .cancel = settings->cancel_hotkey });
//   shortcuts.start();                                             // Again after a change of the permissions.
//
// The shortcuts of the dictation are built in. Another feature adds its own:
//   Subscription area = shortcuts.add({ .keys = [&] { return settings->capture_area_hotkey; }, .pressed = [&] { capture.area(); } });
//   shortcuts.update();                                            // After a change of something that `keys` or `in_use` reads.
#pragma once
#include "../base/signal.hpp"
#include "event_tap.hpp"
#include "matcher.hpp"

namespace cex {

// What the shortcuts control. `Dictation` is the real one.
class DictationControl : NoCopy {
  public:
    using Time = Clock::time_point;
    [[nodiscard]] virtual Take take() const                     = 0;
    virtual void               start(bool hands_free, Time key) = 0;  // `key` is the time of the key press.
    virtual void               stop(Time key)                   = 0;
    virtual void               cancel()                         = 0;
    virtual void               ask_to_cancel()                  = 0;  // The next press of the key for cancel is an answer.
    virtual void               keep_recording()                 = 0;  // The recording goes on without the key.
    virtual void               typed()                          = 0;  // The user pressed a key or a button. A Return that waits must not come.
    // The user clicked during a recording. Calls the function if the click selected neither another app nor a text field.
    virtual void clicked(Fn<void()> elsewhere) = 0;

    Signal<> take_changed;

  protected:
    ~DictationControl() = default;
};

// A shortcut of another feature.
struct Shortcut {
    Fn<std::optional<Binding>()> keys;  // Always with a key, not only modifiers.
    Fn<void()>                   pressed, released;
    Fn<void()>                   tapped, held;              // The release came within 200 ms, or it did not.
    Fn<bool()>                   in_use;                    // The feature needs these keys now, also in a pause: they end a screen recording.
    bool                         during_dictation = false;  // Such as a picture of the screen. Without this, a dictation comes first.
};

class Shortcuts : NoCopy {
  public:
    struct Config {
        std::vector<Binding> dictation = { Binding::dictation() };  // The main shortcut first.
        CancelKey            cancel;
        bool                 cancel_any_phase = false;
        bool                 caps_lock = false, middle_button = false;  // They start and stop a hands-free recording.
        bool                 operator==(const Config &) const = default;
    };

    Shortcuts(KeySource & source, DictationControl & dictation);
    KeySource::Access          start();
    void                       configure(const Config & config);
    [[nodiscard]] Subscription add(Shortcut shortcut);
    void                       update();

    // In a pause, all keys go to the other apps. A pause cancels a dictation.
    void               toggle_pause();
    [[nodiscard]] bool paused() const { return state_ != State::on; }

    // For the settings: the next keys are a new shortcut and not a command.
    void                                   record(Press press, Fn<void(ShortcutRecorder::Done)> done);
    void                                   stop_recording();
    [[nodiscard]] const ShortcutRecorder & recorder() const { return recorder_; }

    // The keys arrive here. A window can also send its own events, if the app has no permission for the event tap.
    void handle(const KeyEvent & e);

    // The shortcut of this dictation. Without a dictation: the main one.
    [[nodiscard]] const Binding & dictation_keys() const { return matchers_.owner().binding(); }

    // The app can set these.
    Fn<bool()> pointer_on_hud;   // The HUD gets the click, so it is not a click in an app.
    Fn<bool()> option_in_use;    // The overlay for pictures of the screen uses ⌥ itself.

    Signal<>                    changed;  // The pause or the recorder.
    Signal<const KeyEvent &>    seen;     // Each event, for a view of the keys.
    Signal<const std::string &> failed;

  private:
    enum class State : uint8_t { on, paused, resuming };
    // The shortcut whose keys are down.
    struct Down {
        std::shared_ptr<Shortcut> shortcut;
        Binding                   keys;
        Clock::time_point         since;
        Timer                     hold;
    };

    KeySource &                          source_;
    DictationControl &                   dictation_;
    Config                               config_;
    Matchers                             matchers_{ config_.dictation };
    std::vector<std::weak_ptr<Shortcut>> shortcuts_;
    std::optional<Down>                  down_;
    State                                state_ = State::on;
    ShortcutRecorder                     recorder_;
    Fn<void(ShortcutRecorder::Done)>     recorded_;
    Clock::time_point                    caps_toggled_{}, caps_off_{};
    Timer                                middle_, resume_;
    Subscription                         on_take_;
    Alive                                alive_;

    void reset_matchers();
    void run(Matcher::Action action, const KeyEvent & e);
    bool follow(const KeyEvent & e);
    bool find(const KeyEvent & e, bool only_in_use);
    void press(std::shared_ptr<Shortcut> s, const Binding & keys, const KeyEvent & e);
    bool may_start(Mods held) const;
    void step_recorder(const KeyEvent & e);
    void on_caps_lock(const KeyEvent & e);
    void on_click(const KeyEvent & e);
    bool toggle(Clock::time_point t);
    void wait_for_release();
};

}  // namespace cex
