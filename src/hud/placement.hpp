// The place of the HUD: at an edge of the screen that has the pointer.
#pragma once
#include "../ui/window.hpp"

namespace cex::hud {

inline constexpr ui::Size kWindow{ 588, 120 };  // Space for the widest pill, a message, and shadows.

struct Place {
    ui::Rect window;             // In screen points.
    bool     at_bottom = true;   // A message shows above the pill, and at the top of the screen below it.
    // The center of the pill in the window.
    [[nodiscard]] ui::Point pill(float height) const { return { kWindow.w / 2, at_bottom ? kWindow.h - 24 - height / 2 : 24 + height / 2 }; }
};
Place place(HudAnchor anchor, const ui::Screen & screen);

// The screen with the pointer. A pointer that only touches the edge of another screen does not count.
class FollowedScreen {
  public:
    void start(const ui::Screen & s) { now_ = s, next_ = {}; }
    [[nodiscard]] const ui::Screen & now() const { return now_; }
    // `at` finds the screen of a point. It runs only when the pointer goes over an edge. Returns true when the screen changes.
    bool step(ui::Point pointer, float dt, const Fn<ui::Screen(ui::Point)> & at);

  private:
    ui::Screen now_, next_;
    float      stay_ = 0;  // Seconds on the next screen.
};

}  // namespace cex::hud
