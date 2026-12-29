// The key of a shortcut while another app uses Secure Input, such as a field for a password or a terminal. The event tap then
// gets only the modifiers, but macOS still sends a registered hotkey to its app.
//
//   Hotkeys hotkeys([&](const KeyEvent & e) { shortcuts.handle(e); });
//   hotkeys.set({ { .code = 9, .letter = key::v } }, held);   // While the user holds ⌥⇧.
//   hotkeys.set({}, 0);                                       // After the release.
//
// Main thread only.
#pragma once
#include "binding.hpp"

#include <span>

struct OpaqueEventHandlerRef;
struct OpaqueEventHotKeyRef;

namespace cex {

class Hotkeys : NoCopy {
  public:
    struct Key {
        KeyCode code = 0, letter = 0;  // The key on this keyboard, and its letter in a shortcut.
        bool    operator==(const Key &) const = default;
    };
    explicit Hotkeys(Fn<void(const KeyEvent &)> on_event) : on_event_(std::move(on_event)) {}
    ~Hotkeys();
    // Replaces the old keys. The other apps do not get them while exactly these modifiers are down.
    void set(std::span<const Key> keys, Mods held);

  private:
    Fn<void(const KeyEvent &)>          on_event_;
    std::vector<OpaqueEventHotKeyRef *> keys_;
    OpaqueEventHandlerRef *             handler_ = nullptr;
    Mods                                held_    = 0;
};

}  // namespace cex
