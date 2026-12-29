#include "matcher.hpp"

#include <ranges>

namespace cex {
namespace {
constexpr auto kTap       = 220ms;  // A shorter press is a tap.
constexpr auto kDoubleTap = 320ms;  // Between two taps.
constexpr auto kChord     = 1s;     // Later, a click or one more modifier does not mean another shortcut.
constexpr auto kEscape    = 300ms;
}  // namespace

using Action = Matcher::Action;
using enum KeyEvent::Kind;

Action Matcher::step(const KeyEvent & e, Take now) {
    const bool cancellable = now.listening() || (now.active() && (escape_.any_phase || !escape_.cancels));
    if (e.kind == down && e.key == key::escape && cancellable) return step_escape(e, now);
    return binding_.key ? step_key(e, now) : step_modifiers(e, now);
}

Action Matcher::step_modifiers(const KeyEvent & e, Take now) {
    const bool early = e.time < press_ + kChord;
    switch (e.kind) {
        case down:
            // The 🌐 key sends its own key event together with fn.
            if (!held_ || e.key == key::chord_breaker || (e.key == key::globe && binding_.fn)) return Action::none;
            // Somebody who talks presses Return for a new line. No other app has a shortcut that begins with such a long hold.
            if ((e.key == key::enter || e.key == key::keypad_enter) && now.listening() && e.time >= press_ + kTap) return Action::none;
            return spoil(now);
        case pointer_drag:
        case pointer_click: return held_ && early ? spoil(now) : Action::none;
        case modifiers: break;
        default: return Action::none;
    }
    const bool match = binding_.matches(e.mods);
    if (match == held_) return Action::none;
    if (match) return press(e.time, now);
    if (!spoiled_ && early && binding_.still_down(e.mods)) return now.hands_free = false, spoil(now);
    if (spoiled_ && e.mods) return Action::none;  // The user releases a longer shortcut key by key.
    return release(e.time, now);
}

Action Matcher::step_key(const KeyEvent & e, Take now) {
    if (!held_) return binding_.completes(e) ? press(e.time, now) : Action::none;
    const bool ends = (e.kind == up && e.key == *binding_.key) || (e.kind == modifiers && binding_.holds() && !binding_.matches(e.mods));
    return ends ? release(e.time, now) : Action::none;
}

Clock::time_point Matcher::escape_from(Take now) const {
    if (!escape_.cancels || !(escape_.any_phase ? now.active() : now.listening())) return Time::max();
    return held_ && binding_.holds() && !now.hands_free && !escape_.any_phase ? press_ + kEscape : Time();
}
Action Matcher::step_escape(const KeyEvent & e, Take now) {
    const bool alone = !e.mods || (held_ && binding_.matches(e.mods));
    if (!e.repeat && alone && e.time >= escape_from(now)) return now.asks ? Action::ask : (interrupt(e.mods), Action::cancel);
    // The user presses ⌥Esc for another app. The release of ⌥ must not count as a tap.
    if (!escape_.cancels && held_ && !binding_.key && !binding_.holds()) spoiled_ = true, tap_.reset();
    return Action::none;
}

Action Matcher::press(Time t, Take now) {
    held_ = true, press_ = t;
    // A press ends a hands-free recording. Only a tap on modifiers waits for the release, because more keys can follow.
    spoiled_ = now.listening() && binding_.press != Press::tap;
    if (spoiled_) return tap_.reset(), Action::stop;
    if (!binding_.holds()) return binding_.key ? toggle(t, now) : Action::none;
    return binding_.press == Press::hold_or_double && second_tap(t) ? Action::start_hands_free : Action::start;
}
Action Matcher::release(Time t, Take now) {
    held_ = false;
    if (std::exchange(spoiled_, false)) return tap_.reset(), Action::none;
    if (!binding_.holds()) return binding_.key ? Action::none : toggle(t, now);
    if (now.hands_free) return Action::none;
    if (binding_.press != Press::hold_or_double || t >= press_ + kTap || now.resumed) return tap_.reset(), Action::stop;
    return tap_ = t, Action::cancel;
}
Action Matcher::toggle(Time t, Take now) {
    if (now.listening()) return tap_.reset(), Action::stop;
    if (now.active() && !now.finishing()) return tap_.reset(), Action::none;  // Two taps in a moment are one.
    if (binding_.press == Press::tap || second_tap(t)) return Action::start_hands_free;
    return tap_ = t, Action::none;
}
bool Matcher::second_tap(Time t) {
    const auto first = std::exchange(tap_, {});
    return first && t >= *first && t <= *first + kDoubleTap;
}

Action Matcher::spoil(Take now) {
    spoiled_ = true, tap_.reset();
    return now.listening() && binding_.holds() && !now.hands_free ? discard(now) : Action::none;
}
void Matcher::interrupt(Mods held) {
    held_ = spoiled_ = !binding_.key && (held_ || held);
    tap_.reset();
}
void Matcher::watch(const KeyEvent & e) {
    tap_.reset();
    if (binding_.key) held_ &= e.kind == modifiers ? binding_.matches(e.mods) : e.kind != up || e.key != *binding_.key;
    else if (e.kind == modifiers) held_ = spoiled_ = e.mods && (held_ || binding_.matches(e.mods));
}

// --- More than one shortcut -------------------------------------------------------------------------------------

void Matchers::set(std::span<const Binding> keys, EscapeRule escape) {
    const auto old = std::exchange(all_, keys | std::views::transform([&](const Binding & b) { return Matcher(b, escape); }) | std::ranges::to<std::vector>());
    // The user can have changed the way to press the same keys.
    const auto same = owner_ ? std::ranges::find_if(all_, [&](const Matcher & m) { return m.binding().conflicts(old[owner_].binding()); }) : all_.end();
    owner_          = same == all_.end() ? 0 : size_t(same - all_.begin());
}
void Matchers::interrupt(Mods held, std::optional<Mods> used) {
    for (Matcher & m : all_)
        if (!used || m.binding().mods() & *used) m.interrupt(held);
}

Action Matchers::step(const KeyEvent & e, Take now) {
    if (!now.listening() && !(now.active() && e.kind == down && e.key == key::escape)) {
        const size_t last = now.active() ? owner_ : 0;
        for (owner_ = 0; owner_ < all_.size(); ++owner_)
            if (const Action a = all_[owner_].step(e, now); a == Action::start || a == Action::start_hands_free) return a;
        return owner_ = last, Action::none;
    }
    Matcher &       owner = all_[owner_];
    const Binding & keys  = owner.binding();
    const auto      other = std::ranges::find_if(all_, [&](const Matcher & m) { return &m != &owner && m.binding().has(e) && (m.binding().key || keys.still_down(e.mods)); });
    if (other != all_.end() && !e.repeat && now.listening() && owner.holding(now) && keys.still_down(e.mods & other->binding().mods())) {
        owner.interrupt(e.mods);
        owner_ = size_t(other - all_.begin());
        switch (other->step(e, {})) {
            case Action::start: return Action::none;  // From now on, the user holds the longer shortcut.
            case Action::start_hands_free: return Action::keep;
            default: return now.resumed ? Action::stop : Action::cancel;  // The first tap of two, or modifiers that wait for the release.
        }
    }
    for (Matcher & m : all_)
        if (&m != &owner) m.watch(e);
    return other == all_.end() ? owner.step(e, now) : Action::none;
}

}  // namespace cex
