// The keys and the mouse of the whole system.
//
// Each key of each app waits for the event tap, so the tap has its own thread. It wakes the main thread only for the events
// in the `KeyFilter`. In an idle app, that is the shortcut itself, and the mouse costs nothing.
//
//   KeySource     What `Shortcuts` needs. Tests use a fake keyboard.
//   EventTap      The real one.
//   KeyReader     The part of the tap that needs no permission: it reads a system event and decides who gets it.
#pragma once
#include "../base/async.hpp"
#include "hotkeys.hpp"
#include "keyboard.hpp"

struct __CGEvent;

namespace cex {

// What the app needs from the keyboard now.
struct KeyFilter {
    bool                 all = false;                             // Each event, also of the mouse, while a dictation runs.
    std::vector<Binding> shortcuts;                               // The other apps do not get the keys of a shortcut.
    Clock::time_point    escape_from = Clock::time_point::max();  // From this time on, Escape alone belongs to this app.
    bool                 caps_lock = false, middle_button = false;
    bool                 operator==(const KeyFilter &) const = default;
};

// Main thread only.
class KeySource : NoCopy {
  public:
    enum class Access : uint8_t { none, listen, full };  // Without `full`, the other apps get all keys too.
    virtual ~KeySource() = default;
    // Call it again after a change of the permissions.
    virtual Access                 start(Fn<void(const KeyEvent &)> on_event) = 0;
    virtual void                   set_filter(const KeyFilter & f)            = 0;
    [[nodiscard]] virtual uint64_t activity() const                           = 0;  // Grows with each key and each click that another app gets.
    [[nodiscard]] virtual bool     all_keys_up() const                        = 0;
    virtual void                   break_chord(Mods held)                     = 0;  // Sends `key::chord_breaker`.
    virtual bool                   switch_caps_lock_off()                     = 0;
};

class KeyReader {
  public:
    struct Answer {
        std::optional<KeyEvent> event;          // For the main thread.
        bool                    taken = false;  // The other apps do not get it.
    };
    Answer read(uint32_t type, __CGEvent * event, Clock::time_point now);
    // After a time without events: the keys that went up in that time, and then the modifiers.
    std::vector<KeyEvent> catch_up(uint64_t flags, const Fn<bool(KeyCode)> & is_down, Clock::time_point now);
    // The keys that complete a shortcut with these modifiers. A hotkey of macOS cannot have 🌐.
    [[nodiscard]] std::vector<Hotkeys::Key> next_keys(Mods held) const;

    KeyFilter filter;
    KeyLayout layout;
    bool      can_take = false;  // The tap has the right to keep an event from the other apps.
    bool      caps_on  = false;
    uint64_t  activity = 0;
    size_t    unseen   = 0;  // The main thread did not handle these events yet. Until then the filter is old, so nothing may get lost.

  private:
    struct Key {
        KeyCode letter = 0;
        bool    down = false, taken = false;
    };
    struct Button {
        double x = 0, y = 0;
        bool   down = false, dragged = false;
    };
    std::array<Key, 256>   keys_{};
    std::array<Button, 32> buttons_{};

    bool   is_shortcut(const KeyEvent & e) const;
    Answer answer(const KeyEvent & e, bool taken = false);
    Answer read_key(KeyEvent e);
    Answer read_button(uint32_t type, __CGEvent * event, KeyEvent e);
};

class EventTap final : public KeySource {
  public:
    EventTap();
    ~EventTap() override;
    Access                 start(Fn<void(const KeyEvent &)> on_event) override;
    void                   set_filter(const KeyFilter & f) override;
    [[nodiscard]] uint64_t activity() const override;
    [[nodiscard]] bool     all_keys_up() const override;
    void                   break_chord(Mods held) override;
    bool                   switch_caps_lock_off() override;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace cex
