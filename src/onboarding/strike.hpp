// What lightning does to an answered message: the bolts from the voice pill, the fire that eats the card, the ash, and the sparks. All of it follows from
// the number of the message and the time.
//
//     const Strike strike(round, 2);
//     strike.fire(p, middle, now);            // Over the card.
//     strike.light_up(lights, p.c, now, 1);   // The lightning, the sparks, and the ash, over everything.
#pragma once
#include "light.hpp"
#include "practice.hpp"

namespace cex::guide {

class Strike {
  public:
    static constexpr float kBurns = .95f, kLasts = kBurns + 1.6f;  // Seconds after the burst.
    static constexpr float kSwell = 1.035f;                        // A card with its whole answer is this much larger.

    Strike(const Round & r, float scale);  // `scale` is the number of pixels for each point.
    [[nodiscard]] float glare(float now) const;  // How much the lightning lights up the card.
    [[nodiscard]] bool  over(float now) const { return now >= burst_ + kLasts; }
    void light_up(Lights & lights, const Look & c, float now, float clear) const { bolts(lights, c, now, clear), ash(lights, c, now, clear); }
    // Draws the page over the parts of the card that burned, and the edge of the fire. The card is around `middle`.
    void fire(Pen & p, Point middle, float now) const;

  private:
    void map_fire();
    void bolts(Lights & lights, const Look & c, float now, float clear) const;
    void ash(Lights & lights, const Look & c, float now, float clear) const;

    uint32_t           seed_;
    float              strike_, burst_;
    Size               card_;
    Point              hit_, place_, target_;  // Where the lightning hits: on the card, and on the stage. `place_` is the corner of the card.
    float              scale_;
    int                w_, h_;
    std::vector<float> map_;  // When the fire comes to each pixel of the card and of the room around it, from 0 to 1.
};

}  // namespace cex::guide
