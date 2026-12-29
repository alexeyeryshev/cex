// Shortcuts: the modifiers with their sides, an optional key, and the way to press them.
#pragma once
#include "../base/clock.hpp"
#include "../base/core.hpp"

namespace cex {

// The modifiers that the user holds, one bit for each side.
using Mods = uint32_t;
namespace mod {
inline constexpr Mods left_cmd = 1 << 0, right_cmd = 1 << 1, left_opt = 1 << 2, right_opt = 1 << 3, left_ctrl = 1 << 4, right_ctrl = 1 << 5,
                      left_shift = 1 << 6, right_shift = 1 << 7, fn = 1 << 8;
inline constexpr Mods cmd = left_cmd | right_cmd, opt = left_opt | right_opt, ctrl = left_ctrl | right_ctrl, shift = left_shift | right_shift;
}  // namespace mod
// Converts the flags of a CGEvent or an NSEvent.
Mods mods_from_flags(uint64_t flags);

using KeyCode = uint16_t;
namespace key {
inline constexpr KeyCode a = 0, c = 8, v = 9, k = 40, slash = 44, comma = 43, enter = 36, keypad_enter = 76, tab = 48, space = 49, backspace = 51, escape = 53, left = 123, right = 124,
                         down = 125, up = 126, caps_lock = 57, microphone = 176, globe = 179;
inline constexpr KeyCode s = 1, d = 2, f = 3, z = 6, q = 12, w = 13, r = 15, home = 115, page_up = 116, forward_delete = 117, end = 119, page_down = 121;
inline constexpr KeyCode digits[] = { 29, 18, 19, 20, 21, 23, 22, 26, 28, 25 };  // The keys "0" to "9".
// No keyboard has this key. The app sends it while the user holds ⌥ alone, so that menus do not see a bare ⌥.
inline constexpr KeyCode chord_breaker = 0x44;
}  // namespace key

std::string            key_name(KeyCode code);  // For files: "V", "F5", "Return", "Key200".
std::optional<KeyCode> key_from_name(std::string_view name);
std::string            key_label(KeyCode code);  // For people: "⌫" and not "Key51".
bool                   works_alone(KeyCode code);  // Nobody types with these keys, so they are shortcuts without modifiers: F1 to F20, Home, End.

enum class Side : uint8_t { off, left, right, any, both };
enum class Press : uint8_t { hold, tap, hold_or_double, double_tap };

struct KeyEvent;

struct Binding {
    Side                   ctrl = Side::off, opt = Side::off, shift = Side::off, cmd = Side::off;
    bool                   fn = false;
    std::optional<KeyCode> key;
    Press                  press = Press::hold;

    bool operator==(const Binding &) const = default;

    static constexpr Binding dictation() { return { .opt = Side::any, .press = Press::hold_or_double }; }
    static constexpr Binding paste_last() { return { .opt = Side::any, .shift = Side::any, .key = key::v, .press = Press::tap }; }

    // "option-auto", "fn-tap", or "custom:2x:lctrl+shift+K".
    static std::optional<Binding> parse(std::string_view text);
    [[nodiscard]] std::string     text() const;
    // "⌥ ⇧ V". "None" for an empty binding.
    [[nodiscard]] std::string keys() const;
    [[nodiscard]] std::vector<std::string> keycaps() const;
    // The keys with their side: "Right ⌥", "⌘ + ⇧", "⌥ ⇧ V".
    [[nodiscard]] std::string chord() const;
    // "Hold / 2x ⌥", and "Hold / 2x ⌥ to dictate".
    [[nodiscard]] std::string gesture() const;
    [[nodiscard]] std::string label() const { return gesture() + " to dictate"; }

    [[nodiscard]] Mods mods() const;                   // All modifiers that can be a part of it.
    [[nodiscard]] bool matches(Mods held) const;       // Exactly its modifiers are down.
    [[nodiscard]] bool still_down(Mods held) const;    // Its modifiers are down, maybe with more of them.
    [[nodiscard]] bool completes(const KeyEvent & e) const;  // This event is the last step of the shortcut.
    [[nodiscard]] bool has(const KeyEvent & e) const;        // The same, or a repeat of its key.
    [[nodiscard]] bool conflicts(const Binding & b) const;   // One press can be both. The way to press does not matter.
    [[nodiscard]] bool holds() const { return press == Press::hold || press == Press::hold_or_double; }  // The user talks while it is down.
    [[nodiscard]] bool only_modifiers() const { return !key; }
    [[nodiscard]] bool only_option() const { return !key && opt != Side::off && cmd == Side::off && ctrl == Side::off && shift == Side::off && !fn; }
    [[nodiscard]] bool only_fn() const { return !key && fn && opt == Side::off && cmd == Side::off && ctrl == Side::off && shift == Side::off; }
    // The one modifier of a binding such as "Right ⌥". The user can select its side in the settings.
    [[nodiscard]] const Side * single_side() const;
    [[nodiscard]] Side *       single_side() { return const_cast<Side *>(std::as_const(*this).single_side()); }
    [[nodiscard]] std::string  side_question() const;  // "Which ⌥ key".

    // The binding for the keys that the user held in the shortcut recorder.
    static std::optional<Binding> from_keys(Mods held, std::optional<KeyCode> key, Press press);
};

// The macOS flag for fn is also on for keys such as F5 and the arrows. This removes it.
Mods without_implied_fn(Mods held, std::optional<KeyCode> key);

// The key that stops a dictation without a paste.
struct CancelKey {
    bool                   escape = true;
    std::optional<Binding> custom;

    bool operator==(const CancelKey &) const = default;

    static std::optional<CancelKey> parse(std::string_view text);  // "esc", "none", or a binding.
    [[nodiscard]] std::string       text() const;
};

// An event of the keyboard or the mouse, from the event tap or from a window.
struct KeyEvent {
    enum class Kind : uint8_t { modifiers, down, up, pointer_down, pointer_drag, pointer_click };
    Kind     kind = Kind::modifiers;
    KeyCode  key  = 0;  // Or the button of the mouse: 0 is the left one.
    Mods     mods = 0;
    bool     repeat = false;
    Clock::time_point time{};
};

// Records a new shortcut in the settings. Modifiers alone end when the user releases all of them. A key ends the recording
// immediately. Escape cancels, and ⌫ selects the default.
class ShortcutRecorder {
  public:
    struct Done {
        enum class Kind : uint8_t { binding, cancelled, use_default } kind;
        Binding binding{};
    };
    void begin(Press press) { *this = {}, active_ = true, press_ = press; }
    void cancel() { *this = {}; }
    [[nodiscard]] bool active() const { return active_; }
    [[nodiscard]] Mods held() const { return held_; }
    [[nodiscard]] Mods peak() const { return peak_; }  // All modifiers that the user held in this recording.
    std::optional<Done> step(const KeyEvent & e);

  private:
    bool  active_ = false;
    Press press_  = Press::hold;
    Mods  held_ = 0, peak_ = 0;
};

}  // namespace cex
