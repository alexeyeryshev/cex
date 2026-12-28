#include "controls.hpp"

namespace cex::hud {
namespace {

constexpr float kGuard = 0.36f, kGrace = 0.085f;  // Seconds.
constexpr float kReadable = 132;                  // Points that the words keep.

}  // namespace

Rect Controls::area(Button b) const {
    if (open_.value < 0.56f || b == Button::none) return {};
    Rect r = pill_;
    return b == Button::cancel ? r.cut_left(wing() + 3) : r.cut_right(wing() + 3);
}
Controls::Button Controls::at(Point p) const {
    for (const Button b : { Button::cancel, right() })
        if (area(b).contains(p)) return b;
    return Button::none;
}

Rect Controls::lane(Rect pill) const {
    const float free = std::max(pill.w - pill.h, 0.f), left = std::clamp(left_inset_.value, 0.f, free), right = std::clamp(right_inset_.value, 0.f, free - left);
    return { pill.x + left, pill.y, pill.w - left - right, pill.h };
}

void Controls::lock() { locked_ = true, guard_ = kGuard; }

void Controls::step(float dt, Rect pill, bool words, Recording recording, Point pointer) {
    const bool shown = open_.value > 0.02f, over = (shown ? pill_ : pill).inset(shown ? -7 : -2).contains(pointer);
    guard_ = std::max(guard_ - dt, 0.f);
    grace_ = recording == Recording::none ? 0 : over ? kGrace : std::max(grace_ - dt, 0.f);
    if (recording != Recording::none) locked_ = recording != Recording::held;
    const bool opens = recording == Recording::hands_free || grace_ > 0;

    if (const Button aimed = words && opens ? at(pointer) : Button::none; aimed != Button::none) {
        // The pill grows with each word. The button must not run away from the pointer, so the words get less space.
        const bool  left = aimed == Button::cancel;
        const float hold = std::max((left ? pill_.x - pill.x : pill.right() - pill_.right()) + wing(), 0.f), other = std::clamp(pill.w - hold - kReadable, 0.f, hold);
        left_inset_  = { left ? hold : other };
        right_inset_ = { left ? other : hold };
    } else {
        left_inset_.step(0, 32, dt), right_inset_.step(0, 32, dt);
    }
    open_.step(opens, opens ? 34 : 29, dt);
    pill_ = lane(pill);
    pill_ = pill_.inset(-wing(), 0);

    const Button hit = opens ? at(pointer) : Button::none;
    cancel_.step(hit == Button::cancel, 47, dt);
    right_.step(hit != Button::none && hit != Button::cancel, 47, dt);
    tilt_.step(hit == Button::none ? 0 : std::clamp((pointer.y - pill.center().y) / 18, -1.f, 1.f), 40, dt);
}

ButtonGlow Controls::glow() const {
    const float flash = guard_ / kGuard;
    return { clamp01(open_.value), clamp01(cancel_.value), clamp01(right_.value) + flash * flash, tilt_.value };
}

void Controls::draw(Sketch & s) const {
    const float shown = smooth(0.38f, 0.96f, open_.value), size = std::clamp(pill_.h / kWing, 0.8f, 1.f);
    if (shown <= 0.001f || pill_.h < 16) return;
    constexpr Ink kPure{ 1, 0.996f, 0.99f, 1 };
    const auto    symbol = [&](float x, const char * name, float points, Ink hot_ink, float hot, float strength) {
        s.symbol(Rect{ x, pill_.center().y, 0, 0 }.inset(-8), name, points * size, fade(mix(kPearlCore, hot_ink, hot), strength * shown));
    };
    symbol(pill_.x + pill_.h / 2, "xmark", 11, mix(kPure, kCoralCore, 0.74f), clamp01(cancel_.value), 0.72f + 0.28f * clamp01(cancel_.value));
    symbol(pill_.right() - pill_.h / 2, locked_ ? "checkmark" : "lock.fill", 12.5f, kPure, locked_ ? 1 : clamp01(right_.value), locked_ ? 0.98f : 0.72f + 0.28f * clamp01(right_.value));
}

}  // namespace cex::hud
