#include "placement.hpp"

namespace cex::hud {

Place place(HudAnchor anchor, const ui::Screen & s, float height, float gap) {
    const bool notch = s.notch > 0;
    if (anchor == HudAnchor::automatic) anchor = notch ? HudAnchor::notch : HudAnchor::bottom;
    if (anchor == HudAnchor::notch && !notch) anchor = HudAnchor::top;
    const ui::Rect v = s.visible;
    // The window never goes to another screen.
    const auto window_at = [&](float y, float top) {
        const auto inside = [](float at, float from, float to) { return std::round(std::clamp(at, from, std::max(to, from))); };
        return ui::Rect{ inside(s.frame.center().x - kWindow.w / 2, v.x, v.right() - kWindow.w), inside(y, top, v.bottom() - kWindow.h), kWindow.w, kWindow.h };
    };
    if (anchor == HudAnchor::notch) return { window_at(s.frame.y + s.notch_height + 4, s.frame.y), false };
    if (anchor == HudAnchor::top) return { window_at(v.y + 12, v.y), false };
    // On a small screen, the top limits the gap.
    gap = std::clamp(gap, 0.f, std::max(v.bottom() - std::max(v.y, s.frame.y + s.notch_height) - height, 0.f));
    const ui::Rect window = window_at(v.bottom() - gap + kEdge - kWindow.h, v.y);
    return { window, true, std::clamp(gap - (v.bottom() - window.bottom()), 0.f, kWindow.h - height) };
}

bool FollowedScreen::step(ui::Point pointer, float dt, const Fn<ui::Screen(ui::Point)> & at) {
    constexpr float kStay = 0.12f;
    if (now_.frame.contains(pointer)) return next_ = {}, false;
    if (next_.frame.contains(pointer)) stay_ += dt;
    else next_ = at(pointer), stay_ = 0;
    if (next_.id == now_.id || stay_ < kStay - 1e-4f) return false;
    return now_ = std::exchange(next_, {}), true;
}

}  // namespace cex::hud
