#include "placement.hpp"

namespace cex::hud {

Place place(HudAnchor anchor, const ui::Screen & s) {
    const bool notch = s.notch > 0;
    if (anchor == HudAnchor::automatic) anchor = notch ? HudAnchor::notch : HudAnchor::bottom;
    if (anchor == HudAnchor::notch && !notch) anchor = HudAnchor::top;
    const ui::Rect v   = s.visible;
    const float    top = anchor == HudAnchor::notch ? s.frame.y : v.y, x = s.frame.center().x - kWindow.w / 2;
    const float    y   = anchor == HudAnchor::notch ? s.frame.y + s.notch_height + 4 : anchor == HudAnchor::top ? v.y + 12 : v.bottom() - kWindow.h - 12;
    return { .window    = { std::round(std::clamp(x, v.x, std::max(v.right() - kWindow.w, v.x))), std::round(std::clamp(y, top, std::max(v.bottom() - kWindow.h, top))), kWindow.w, kWindow.h },
             .at_bottom = anchor == HudAnchor::bottom };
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
