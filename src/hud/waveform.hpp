// Draws the waveform pill: the plate, the lights of the motion, and the two beams in one of five looks.
#pragma once
#include "oscilloscope.hpp"
#include "sketch.hpp"

namespace cex::hud {

struct WaveformLook {
    Scope scope  = Scope::hex_pearl;
    float size   = 1;      // The scale of the picture.
    float extra  = 0;      // Points of width for the open buttons.
    bool  on_glass = false;  // Native glass is behind the picture, so it needs no plate.
};
void draw_waveform(Sketch & s, const Oscilloscope & scope, const Pose & pose, Point center, const WaveformLook & look = {});

}  // namespace cex::hud
