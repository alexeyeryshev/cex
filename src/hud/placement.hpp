// The place of the HUD: at an edge of the screen that has the pointer.
#pragma once
#include "../ui/window.hpp"

namespace cex::hud {

inline constexpr ui::Size kWindow{ 588, 120 };  // Space for the widest pill, a message, and shadows.
inline constexpr float    kEdge = 24;           // From the pill to the edge of the window. The shadow needs it.
inline constexpr float    kGap  = 24;           // From a pill at the bottom to the Dock, if the user did not choose another gap.

struct Place {
    ui::Rect window;             // In screen points.
    bool     at_bottom = true;   // A message shows above the pill, and at the top of the screen below it.
    float    edge      = kEdge;  // The window stays on its screen, so a pill near the Dock is nearer to the edge of the window.
    // The center of the pill in the window.
    [[nodiscard]] ui::Point pill(float height) const { return { kWindow.w / 2, at_bottom ? kWindow.h - edge - height / 2 : edge + height / 2 }; }
    bool                    operator==(const Place &) const = default;
};
// `height` is the height of the pill. `gap` has an effect only at the bottom.
Place place(HudAnchor anchor, const ui::Screen & screen, float height, float gap = kGap);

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
