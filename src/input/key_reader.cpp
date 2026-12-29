#include "event_tap.hpp"

#include <ApplicationServices/ApplicationServices.h>
#include <algorithm>

namespace cex {
using enum KeyEvent::Kind;

bool KeyReader::is_shortcut(const KeyEvent & e) const {
    if (e.kind == down && e.key == key::escape && !e.mods && !e.repeat && e.time >= filter.escape_from) return true;
    return std::ranges::any_of(filter.shortcuts, [&](const Binding & b) { return b.completes(e); });
}
KeyReader::Answer KeyReader::answer(const KeyEvent & e, bool taken) {
    if (!unseen && !filter.all && !is_shortcut(e)) return { .taken = taken };
    ++unseen;
    return { e, taken };
}

KeyReader::Answer KeyReader::read(uint32_t type, CGEventRef event, Clock::time_point now) {
    const auto field = [&](CGEventField f) { return CGEventGetIntegerValueField(event, f); };
    const auto flags = CGEventGetFlags(event);
    KeyEvent   e{ .mods = mods_from_flags(flags), .time = now };
    if (field(kCGEventSourceUserData) == kOwnEvent) return { .taken = can_take && type != kCGEventFlagsChanged && field(kCGKeyboardEventKeycode) == key::chord_breaker };
    switch (type) {
        case kCGEventKeyDown:
        case kCGEventKeyUp:
            e.kind   = type == kCGEventKeyUp ? up : down;
            e.key    = KeyCode(field(kCGKeyboardEventKeycode));
            e.repeat = field(kCGKeyboardEventAutorepeat) != 0;
            return read_key(e);
        case kCGEventFlagsChanged: {
            const bool on = flags & kCGEventFlagMaskAlphaShift;
            if (std::exchange(caps_on, on) == on || !filter.caps_lock || field(kCGKeyboardEventKeycode) != key::caps_lock) return answer(e);
            e.kind = on ? down : up, e.key = key::caps_lock;
            return ++unseen, Answer{ e };
        }
        default: return read_button(type, event, e);
    }
}

// A key keeps its letter and its owner until it goes up, also if the user releases ⌘ first or changes the layout.
KeyReader::Answer KeyReader::read_key(KeyEvent e) {
    if (e.key >= keys_.size()) return answer(e);
    Key &      k     = keys_[e.key];
    const bool press = e.kind == down && !e.repeat;
    if (press || !k.down) k.letter = layout.letter(e.key, e.mods);
    e.key = k.letter;
    if (press) k.down = true, k.taken = can_take && is_shortcut(e), activity += !k.taken;
    const bool taken = k.taken;
    if (e.kind == up) k = {};
    return answer(e, taken);
}

KeyReader::Answer KeyReader::read_button(uint32_t type, CGEventRef event, KeyEvent e) {
    constexpr KeyCode middle = 2;
    e.key                    = KeyCode(CGEventGetIntegerValueField(event, kCGMouseEventButtonNumber));
    if (e.key >= buttons_.size() || (!filter.all && !(filter.middle_button && e.key == middle))) return {};
    Button &   b  = buttons_[e.key];
    const auto at = CGEventGetLocation(event);
    if (type == kCGEventLeftMouseDown || type == kCGEventRightMouseDown || type == kCGEventOtherMouseDown) {
        b      = { at.x, at.y, true };
        e.kind = pointer_down;
    } else {
        // One press gives one more event: a drag or a click.
        const bool   ends = type == kCGEventLeftMouseUp || type == kCGEventRightMouseUp || type == kCGEventOtherMouseUp;
        const bool   open = b.down && !b.dragged;
        const double far  = e.key == middle ? 4 : 8;  // In points.
        if (ends) b.down = false;
        if (open) b.dragged = std::hypot(at.x - b.x, at.y - b.y) >= far;
        if (!open || (!b.dragged && !ends)) return {};
        e.kind = b.dragged ? pointer_drag : pointer_click;
    }
    return ++unseen, Answer{ e };
}

std::vector<Hotkeys::Key> KeyReader::next_keys(Mods held) const {
    std::vector<Hotkeys::Key> out;
    for (const Binding & b : filter.shortcuts) {
        if (!held || !b.key || b.fn || !b.matches(held) || std::ranges::contains(out, *b.key, &Hotkeys::Key::letter)) continue;
        for (KeyCode code = 0; code < 128; ++code)
            if (layout.letter(code, held) == *b.key) out.push_back({ code, *b.key });
    }
    return out;
}

std::vector<KeyEvent> KeyReader::catch_up(uint64_t flags, const Fn<bool(KeyCode)> & is_down, Clock::time_point now) {
    std::vector<KeyEvent> out;
    KeyEvent              e{ .kind = up, .mods = mods_from_flags(flags), .time = now };
    for (size_t code = 0; code < keys_.size(); ++code) {
        if (!keys_[code].down || is_down(KeyCode(code))) continue;
        e.key = std::exchange(keys_[code], {}).letter;
        out.push_back(e);
    }
    e.kind = modifiers, e.key = 0;
    out.push_back(e);
    buttons_ = {};
    caps_on  = flags & kCGEventFlagMaskAlphaShift;
    unseen += out.size();
    return out;
}

}  // namespace cex
