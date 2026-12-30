// The keyboard layout, and key presses that the app sends.
//
// A `KeyCode` is a place on a US keyboard, and a shortcut means the letter there. The layout finds the letter of a pressed
// key, so ⌥⇧V works on a Dvorak keyboard, and ⌘V goes to the key that types "v".
#pragma once
#include "binding.hpp"

#include <array>
#include <span>

namespace cex {

class KeyLayout {
  public:
    KeyLayout();                 // The US layout.
    static KeyLayout current();  // Of the user. Main thread only.
    // From the `uchr` data of a layout. A key without a Latin letter there, such as in a Russian layout, uses `latin`.
    static KeyLayout from(std::span<const uint8_t> uchr, std::span<const uint8_t> latin = {});

    // Some layouts change while ⌘ is down.
    [[nodiscard]] KeyCode letter(KeyCode pressed, Mods held) const;
    [[nodiscard]] KeyCode key_for(KeyCode letter) const;  // The key to press with ⌘.

  private:
    using Table = std::array<uint8_t, 128>;
    Table plain_, command_;
};

// The accessibility permission, for all apps. From macOS 27.3 on, the user can also give it for some apps only. Then macOS
// calls this app trusted, but the event tap gets no keys. The user can change it at any time, and the question is cheap.
bool can_press_keys();
void ask_to_press_keys();   // Shows the question of macOS.
bool has_choice_of_apps();  // Does this macOS have the choice between all apps and some apps?

// Our own events have this value in `kCGEventSourceUserData`, so our event tap does not see them as keys of the user.
inline constexpr int64_t kOwnEvent = 0x436578;
// Presses and releases a key. If the app cannot press keys, nothing happens and the result is false.
bool press_key(KeyCode code, Mods held = 0);
// One key press for the whole text. macOS cuts it off after 20 UTF-16 units.
bool type_text(std::string_view text);

}  // namespace cex
