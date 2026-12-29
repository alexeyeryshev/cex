#include "binding.hpp"

#include "../base/text.hpp"

#include <algorithm>
#include <array>

namespace cex {
namespace {

// The names of the keys on a US keyboard, by key code.
constexpr auto kKeys = std::to_array<std::pair<KeyCode, std::string_view>>({
    { 0, "A" },      { 1, "S" },       { 2, "D" },       { 3, "F" },       { 4, "H" },      { 5, "G" },     { 6, "Z" },      { 7, "X" },
    { 8, "C" },      { 9, "V" },       { 11, "B" },      { 12, "Q" },      { 13, "W" },     { 14, "E" },    { 15, "R" },     { 16, "Y" },
    { 17, "T" },     { 18, "1" },      { 19, "2" },      { 20, "3" },      { 21, "4" },     { 22, "6" },    { 23, "5" },     { 24, "=" },
    { 25, "9" },     { 26, "7" },      { 27, "-" },      { 28, "8" },      { 29, "0" },     { 30, "]" },    { 31, "O" },     { 32, "U" },
    { 33, "[" },     { 34, "I" },      { 35, "P" },      { 36, "Return" }, { 37, "L" },     { 38, "J" },    { 39, "'" },     { 40, "K" },
    { 41, ";" },     { 42, "\\" },     { 43, "," },      { 44, "/" },      { 45, "N" },     { 46, "M" },    { 47, "." },     { 48, "Tab" },
    { 49, "Space" }, { 50, "`" },      { 96, "F5" },     { 97, "F6" },     { 98, "F7" },    { 99, "F3" },   { 100, "F8" },   { 101, "F9" },
    { 103, "F11" },  { 105, "F13" },   { 107, "F14" },   { 109, "F10" },   { 111, "F12" },  { 113, "F15" }, { 115, "Home" }, { 116, "PageUp" },
    { 118, "F4" },   { 119, "End" },   { 120, "F2" },    { 121, "PageDown" }, { 122, "F1" }, { 123, "Left" }, { 124, "Right" }, { 125, "Down" },
    { 126, "Up" },   { 176, "Mic" },
});

// Keys whose events always carry the fn flag.
bool implies_fn(KeyCode k) { return works_alone(k) || k == 114 || k == key::forward_delete || (k >= key::left && k <= key::up); }

struct Group {
    Side Binding::*  side;
    std::string_view name, glyph;
    Mods             left, right;
};
constexpr Group kGroups[] = {
    { &Binding::ctrl, "ctrl", "⌃", mod::left_ctrl, mod::right_ctrl },
    { &Binding::opt, "opt", "⌥", mod::left_opt, mod::right_opt },
    { &Binding::shift, "shift", "⇧", mod::left_shift, mod::right_shift },
    { &Binding::cmd, "cmd", "⌘", mod::left_cmd, mod::right_cmd },
};

constexpr std::string_view side_prefix(Side s) { return s == Side::left ? "l" : s == Side::right ? "r" : s == Side::both ? "b" : ""; }

struct Preset {
    std::string_view name;
    Binding          binding;
};
constexpr Preset kPresets[] = {
    { "option", { .opt = Side::any } },         { "cmd-shift", { .shift = Side::any, .cmd = Side::any } }, { "right-option", { .opt = Side::right } },
    { "both-options", { .opt = Side::both } },  { "fn", { .fn = true } },
};
struct PressName {
    Press            press;
    std::string_view suffix, prefix, verb;
};
constexpr PressName kPresses[] = {
    { Press::tap, "-tap", "tap:", "Tap" },
    { Press::hold_or_double, "-auto", "auto:", "Hold / 2x" },
    { Press::double_tap, "-2x", "2x:", "Double-tap" },
    { Press::hold, "", "hold:", "Hold" },
};
const PressName & press_name(Press p) { return *std::ranges::find(kPresses, p, &PressName::press); }

bool has_modifier(const Binding & b) {
    return b.fn || std::ranges::any_of(kGroups, [&](const Group & g) { return b.*g.side != Side::off; });
}

std::optional<Binding> parse_custom(std::string_view text) {
    Binding b;
    if (const size_t colon = text.find(':'); colon != text.npos) {
        const auto it = std::ranges::find(kPresses, text.substr(0, colon + 1), &PressName::prefix);
        if (it == std::end(kPresses)) return {};
        b.press = it->press;
        text.remove_prefix(colon + 1);
    }
    bool any = false;
    for (const auto part : split(text, '+')) {
        if (part.empty()) continue;
        any = true;
        if (part == "fn") {
            b.fn = true;
            continue;
        }
        const bool found = std::ranges::any_of(kGroups, [&](const Group & g) {
            for (const Side s : { Side::any, Side::left, Side::right, Side::both })
                if (part.size() == side_prefix(s).size() + g.name.size() && part.starts_with(side_prefix(s)) && part.ends_with(g.name)) return b.*g.side = s, true;
            return false;
        });
        if (found) continue;
        if (!(b.key = key_from_name(part))) return {};
    }
    if (!any || (!has_modifier(b) && b.key && !works_alone(*b.key))) return {};
    return b;
}

}  // namespace

Mods mods_from_flags(uint64_t flags) {
    struct Bit {
        uint64_t flag;
        Mods     mod;
    };
    constexpr Bit sides[]  = { { 0x01, mod::left_ctrl }, { 0x02, mod::left_shift }, { 0x04, mod::right_shift }, { 0x08, mod::left_cmd },
                               { 0x10, mod::right_cmd }, { 0x20, mod::left_opt },   { 0x40, mod::right_opt },   { 0x2000, mod::right_ctrl } };
    constexpr struct {
        uint64_t flag;
        Mods     both, left;
    } groups[] = { { 1 << 20, mod::cmd, mod::left_cmd }, { 1 << 19, mod::opt, mod::left_opt }, { 1 << 18, mod::ctrl, mod::left_ctrl }, { 1 << 17, mod::shift, mod::left_shift } };
    Mods out = flags & 1 << 23 ? mod::fn : 0;
    for (const auto & [flag, side] : sides)
        if (flags & flag) out |= side;
    // An event from another program can have no side. It counts as the left key.
    for (const auto & g : groups) {
        if (!(flags & g.flag)) out &= ~g.both;
        else if (!(out & g.both)) out |= g.left;
    }
    return out;
}

std::string key_name(KeyCode code) {
    const auto it = std::ranges::find(kKeys, code, &decltype(kKeys)::value_type::first);
    return it != kKeys.end() ? std::string(it->second) : std::format("Key{}", code);
}
std::optional<KeyCode> key_from_name(std::string_view name) {
    const auto it = std::ranges::find(kKeys, name, &decltype(kKeys)::value_type::second);
    if (it != kKeys.end()) return it->first;
    if (!name.starts_with("Key")) return {};
    const auto n = parse_number<uint8_t>(name.substr(3));
    return n ? std::optional<KeyCode>(*n) : std::nullopt;
}
std::string key_label(KeyCode code) { return code == key::backspace ? "⌫" : code == key::escape ? "Esc" : key_name(code); }
bool        works_alone(KeyCode code) {
    constexpr KeyCode keys[] = { 122, 120, 99, 118, 96, 97, 98, 100, 101, 109, 103, 111, 105, 107, 113, 106, 64, 79, 80, 90, key::microphone, key::home, key::end, key::page_up, key::page_down };
    return std::ranges::contains(keys, code);
}

Mods without_implied_fn(Mods held, std::optional<KeyCode> key) { return key && implies_fn(*key) ? held & ~mod::fn : held; }

std::optional<Binding> Binding::parse(std::string_view s) {
    s = trim(s);
    if (s.starts_with("custom:")) return parse_custom(s.substr(7));
    for (const auto & p : kPresses) {
        if (!s.ends_with(p.suffix)) continue;
        const auto it = std::ranges::find(kPresets, s.substr(0, s.size() - p.suffix.size()), &Preset::name);
        if (it == std::end(kPresets)) return {};
        Binding b = it->binding;
        b.press   = p.press;
        return b;
    }
    return {};
}

std::string Binding::text() const {
    const auto & p = press_name(press);
    for (const auto & preset : kPresets) {
        Binding b = preset.binding;
        b.press   = press;
        if (b == *this) return std::format("{}{}", preset.name, p.suffix);
    }
    std::vector<std::string> parts;
    for (const auto & g : kGroups)
        if (this->*g.side != Side::off) parts.push_back(std::format("{}{}", side_prefix(this->*g.side), g.name));
    if (fn) parts.emplace_back("fn");
    if (key) parts.push_back(key_name(*key));
    return std::format("custom:{}{}", press == Press::hold ? "" : p.prefix, join(parts, "+"));
}

std::vector<std::string> Binding::keycaps() const {
    std::vector<std::string> out;
    if (fn) out.emplace_back("Fn");
    for (const auto & g : kGroups) {
        if (this->*g.side == Side::off) continue;
        out.emplace_back(g.glyph);
        if (this->*g.side == Side::both) out.emplace_back(g.glyph);
    }
    if (key) out.push_back(key_label(*key));
    return out;
}
std::string Binding::keys() const {
    const auto caps = keycaps();
    return caps.empty() ? "None" : join(caps, " ");
}
std::string Binding::chord() const {
    if (only_option()) return opt == Side::both ? "⌥ + ⌥" : opt == Side::right ? "Right ⌥" : opt == Side::left ? "Left ⌥" : "⌥";
    if (*this == Binding{ .shift = Side::any, .cmd = Side::any, .press = press }) return "⌘ + ⇧";
    return keys();
}
std::string Binding::gesture() const { return std::format("{} {}", press_name(press).verb, chord()); }

Mods Binding::mods() const {
    Mods out = fn ? mod::fn : 0;
    for (const auto & g : kGroups) {
        const Side s = this->*g.side;
        if (s != Side::off && s != Side::right) out |= g.left;
        if (s != Side::off && s != Side::left) out |= g.right;
    }
    return out;
}
bool Binding::still_down(Mods held) const {
    const Mods all = mods();
    return (!fn || held & mod::fn) && std::ranges::all_of(kGroups, [&](const Group & g) {
               const Mods group = all & (g.left | g.right);
               return this->*g.side == Side::any ? (held & group) != 0 : (held & group) == group;
           });
}
bool Binding::matches(Mods held) const {
    if (!fn) held = without_implied_fn(held, key);
    return !(held & ~mods()) && still_down(held);
}
bool Binding::has(const KeyEvent & e) const {
    using enum KeyEvent::Kind;
    return (key ? e.kind == down && e.key == *key : e.kind == modifiers) && matches(e.mods);
}
bool Binding::completes(const KeyEvent & e) const { return !e.repeat && has(e); }
bool Binding::conflicts(const Binding & b) const {
    const Mods own = mods(), other = b.mods();
    return key == b.key && fn == b.fn && std::ranges::all_of(kGroups, [&](const Group & g) {
               const Mods sides = g.left | g.right;
               return own & other & sides || !((own | other) & sides);
           });
}

const Side * Binding::single_side() const {
    if (key || fn) return nullptr;
    const Side * found = nullptr;
    for (const auto & g : kGroups) {
        const Side & s = this->*g.side;
        if (s == Side::off) continue;
        if (found || s == Side::both) return nullptr;
        found = &s;
    }
    return found;
}
std::string Binding::side_question() const {
    const auto caps = keycaps();
    return single_side() ? std::format("Which {} key", caps[0]) : "Shortcut side";
}

std::optional<Binding> Binding::from_keys(Mods held, std::optional<KeyCode> code, Press press) {
    held = without_implied_fn(held, code);
    if (!held && !(code && works_alone(*code))) return {};
    Binding b{ .fn = (held & mod::fn) != 0, .key = code, .press = press };
    int     groups = b.fn;
    for (const auto & g : kGroups) groups += (held & (g.left | g.right)) != 0;
    // One modifier alone keeps its side, so a shortcut with the right ⌥ does not use the left ⌥.
    const bool keep_side = !code && groups == 1;
    for (const auto & g : kGroups) {
        const bool l = held & g.left, r = held & g.right;
        b.*g.side = l && r ? Side::both : !l && !r ? Side::off : !keep_side ? Side::any : l ? Side::left : Side::right;
    }
    return b;
}

std::optional<CancelKey> CancelKey::parse(std::string_view s) {
    s = trim(s);
    if (equal_ascii(s, "esc") || equal_ascii(s, "escape") || equal_ascii(s, "default")) return CancelKey{};
    if (s.empty() || equal_ascii(s, "none") || equal_ascii(s, "off") || equal_ascii(s, "disabled")) return CancelKey{ .escape = false, .custom = {} };
    const auto b = Binding::parse(s);
    if (!b || !b->key) return {};
    if (b->key == key::escape && b->matches(0)) return CancelKey{};
    return CancelKey{ .escape = false, .custom = b };
}
std::string CancelKey::text() const { return custom ? custom->text() : escape ? "esc" : "none"; }

std::optional<ShortcutRecorder::Done> ShortcutRecorder::step(const KeyEvent & e) {
    using enum Done::Kind;
    if (!active_) return {};
    if (e.kind == KeyEvent::Kind::down) {
        if (e.repeat || e.key == key::chord_breaker || e.key == key::globe) return {};
        if (e.key == key::escape) return cancel(), Done{ cancelled };
        if (e.key == key::backspace && !e.mods && !held_) return cancel(), Done{ use_default };
        const auto b = Binding::from_keys(e.mods | held_, e.key, press_);
        if (!b) return {};
        return cancel(), Done{ binding, *b };
    }
    if (e.kind == KeyEvent::Kind::modifiers) {
        held_ = e.mods;
        peak_ |= e.mods;
        if (held_ || !peak_) return {};
        const auto b = Binding::from_keys(peak_, {}, press_);
        cancel();
        return b ? Done{ binding, *b } : Done{ cancelled };
    }
    return {};
}

}  // namespace cex
