// Decides from the keys when a dictation starts and stops. A pure state machine, so a test can play any keys.
//
//   Matcher matcher(Binding::dictation());
//   matcher.step(option_down, {})                                        gives Action::start
//   matcher.step(option_up, { .phase = Take::Phase::listening })         gives Action::stop
//
// Each step gets the state of the dictation, so the two never disagree. `Matchers` does the same for more than one shortcut.
#pragma once
#include "binding.hpp"

#include <algorithm>
#include <span>

namespace cex {

// The state of one dictation. `dictation/machine.hpp` owns it.
struct Take {
    enum class Phase : uint8_t {
        idle,
        listening,
        tail,       // The user stopped, but the last word is still on its way to the microphone.
        finishing,  // The text is not in the app yet.
    } phase           = Phase::idle;
    bool hands_free   = false;  // The recording continues without the key.
    bool resumed      = false;  // The user pressed the key again in the tail. The words before this press are safe.
    bool heard        = false;  // The user said something.
    bool asks         = false;  // The recording is long, so the key for cancel asks first.
    bool return_waits = false;  // After the paste, the dictation presses Return in a moment. A key of the user prevents it.

    [[nodiscard]] bool active() const { return phase != Phase::idle; }
    [[nodiscard]] bool listening() const { return phase == Phase::listening; }
    [[nodiscard]] bool finishing() const { return phase == Phase::finishing; }
    bool               operator==(const Take &) const = default;
};

struct EscapeRule {
    bool cancels   = true;
    bool any_phase = false;  // Also after the stop, and directly after the start.
    bool operator==(const EscapeRule &) const = default;
};

class Matcher {
  public:
    enum class Action : uint8_t {
        none,
        start,
        start_hands_free,
        stop,
        cancel,
        ask,   // The user must press the key for cancel again.
        keep,  // The recording goes on without the key. Only `Matchers` needs this.
    };

    explicit Matcher(const Binding & binding, EscapeRule escape = {}) : binding_(binding), escape_(escape) {}
    Action step(const KeyEvent & e, Take now);
    // Another shortcut used the held modifiers. They start a dictation again only after the user releases them.
    void interrupt(Mods held);
    // The dictation belongs to another shortcut. This one only remembers what the user holds, so that a release does nothing.
    void watch(const KeyEvent & e);

    [[nodiscard]] const Binding &   binding() const { return binding_; }
    [[nodiscard]] bool              held() const { return held_; }
    [[nodiscard]] Clock::time_point pressed_at() const { return press_; }
    // The user talks while modifiers are down. A longer shortcut can still take them over: ⌥ becomes ⌥⇧V.
    [[nodiscard]] bool holding(Take now) const { return held_ && !binding_.key && binding_.holds() && !now.hands_free; }
    // Escape alone cancels from this time on. Before it, the user probably presses a shortcut such as ⌥Esc.
    [[nodiscard]] Clock::time_point escape_from(Take now) const;

  private:
    Binding    binding_;
    EscapeRule escape_;
    bool       held_    = false;
    bool       spoiled_ = false;  // The held modifiers belong to another shortcut, or the press did its work. The release does nothing.

    using Time = Clock::time_point;
    Time                press_{};  // The last one.
    std::optional<Time> tap_;      // The first tap of two.

    Action step_modifiers(const KeyEvent & e, Take now);
    Action step_key(const KeyEvent & e, Take now);
    Action step_escape(const KeyEvent & e, Take now);
    Action press(Time t, Take now);
    Action release(Time t, Take now);
    Action toggle(Time t, Take now);
    Action spoil(Take now);
    static Action discard(Take now) { return now.resumed ? Action::stop : Action::cancel; }  // This press was not for a dictation.
    bool   second_tap(Time t);
};

// All shortcuts of the dictation. The one that starts a dictation owns it: only its keys end it, and the keys of the others do
// nothing. But ⌥ alone gives its recording to ⌥Space, because the user presses the longer shortcut key by key. After the
// recording, each shortcut can start again.
class Matchers {
  public:
    using Action = Matcher::Action;

    // The first one is the main shortcut. A dictation that began without a key belongs to it.
    explicit Matchers(std::span<const Binding> keys, EscapeRule escape = {}) { set(keys, escape); }
    void   set(std::span<const Binding> keys, EscapeRule escape);  // A dictation keeps its shortcut.
    Action step(const KeyEvent & e, Take now);
    void   interrupt(Mods held, std::optional<Mods> used = {});    // Only the shortcuts with one of the used modifiers.
    void   end() { owner_ = 0; }                                   // The dictation ended.

    [[nodiscard]] const Matcher & owner() const { return all_[owner_]; }
    [[nodiscard]] bool            held() const { return std::ranges::any_of(all_, &Matcher::held); }

  private:
    std::vector<Matcher> all_;
    size_t               owner_ = 0;
};

}  // namespace cex
