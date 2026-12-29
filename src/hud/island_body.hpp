// The body of a glass island above the other windows, such as the capsule of a meeting. Its walls move to the size of the content like springs, and
// it goes away as a small drop. Content that comes or goes dissolves, and it always stays between the walls.
//
//     IslandBody body;
//     body.enter({ 228, 44 });
//     if (body.step({ 228, 44 }, dt)) ui.frame_after(0ms);     // In each layout pass, with the size that the content needs.
//     const Size now = body.size();
//     dissolve(canvas, bar, middle, presence, { .fit = body.fit(bar.w) }, [&] { draw_content(); });
//     body.leave();                                            // Then `step` until `gone()`. `come_back()` changes its mind.
#pragma once
#include "../ui/glass.hpp"
#include "curves.hpp"

namespace cex::hud {

inline constexpr float kIslandRound = 22;  // The corners of an island. A pill is two of them.

// The walls, and all that hangs on them. A list that folds. Content that comes, and content that goes. One symbol that becomes another. A fade.
inline constexpr Swing kWalls = swing(0.34f, 0.20f), kFold = swing(0.30f), kCome = swing(0.25f), kGo = swing(0.19f), kSwap = swing(0.24f), kFade = swing(0.16f);

struct IslandBody {
    float low   = 2 * kIslandRound;  // The smallest height. The walls never go below it, also not for a moment.
    bool  folds = false;             // Without a bounce, the walls do not touch the content when the island becomes narrower.
    bool  still = false;             // The user wants reduced motion: the island only fades.
    Glide width, height, scale, rise, alpha;
    Glide round;                     // From the corners of the island, 0, to the corners of a drop, 1.

    void enter(ui::Size to);
    void leave();
    void come_back() { leaves_ = false; }
    bool step(ui::Size to, float dt);  // False when all rests.

    [[nodiscard]] bool     leaves() const { return leaves_; }
    [[nodiscard]] bool     gone() const { return leaves_ && alpha.value <= 0; }
    [[nodiscard]] ui::Size size() const { return { width.value * scale.value, height.value * scale.value }; }
    [[nodiscard]] float    radius() const;
    // How much content that needs the width `span` must shrink now. 1 is not at all.
    [[nodiscard]] float    fit(float span) const { return clamp01((width.value - 4) / std::max(span - 12, 1.f)) * (1 - 0.17f * round.value); }

  private:
    bool  leaves_ = false;
    float hold_   = 0;  // Seconds before the drop fades.
};

// A value of a part on the island, on one of these springs. The view keeps it, and the first call starts at the target. `dt` is zero in a pass that does
// not move anything.
float glide(ui::Ui & ui, float to, Swing s, float dt, ui::Here here = {});

// Content with a presence `q` from 0 to 1. Without its full presence, it is transparent, soft, and a little smaller.
struct Dissolve {
    float fit   = 1;      // Not larger than this.
    float small = 0.92f;  // The size at the start,
    float blur  = 16;     // and the blur.
    bool  still = false;  // Reduced motion: it is only transparent.
};
void dissolve(ui::Canvas & canvas, ui::Rect area, ui::Point middle, float q, const Dissolve & how, const Fn<void()> & body);

// Content of a glass island. It takes clicks only while it is `live`. If not, it covers all controls below it, so an early click has no effect.
void content(ui::Ui & ui, ui::Rect area, bool live, const Fn<void()> & body);

// The time since the last frame, in seconds. The first step after a rest is short, so nothing jumps, and a late frame does not jump either.
class FrameTime {
  public:
    // `moved`: the last frame asked for this one.
    float step(double now, bool moved) {
        const double before = std::exchange(last_, now);
        return moved ? std::clamp(static_cast<float>(now - before), 0.f, 0.05f) : 1 / 120.f;
    }

  private:
    double last_ = 0;
};

}  // namespace cex::hud
