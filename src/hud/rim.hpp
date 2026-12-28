// The light on the edge of the Live Words pill. It makes a fast lap when the pill shows and a second lap with the first word. Then it stays at the
// right end, where the words come in, and follows the voice.
#pragma once
#include "oscilloscope.hpp"
#include "sketch.hpp"

namespace cex::hud {

class RimLight {
  public:
    void launch() { *this = {}; }
    // `level` is the level of the voice, and `words` says that the pill has words.
    void step(float dt, float level, const Oscilloscope::State & scope, bool words);
    [[nodiscard]] RimGlow glow(Size pill, const Oscilloscope::State & scope) const;
    [[nodiscard]] float   voice() const { return voice_; }  // Slow, for the edge of the waveform pill.

  private:
    float angle_ = 0, speed_ = 27, dock_ = 0, age_ = 0;
    bool  docks_ = false;
    float pressure_ = 0, accent_ = 0;          // The circle follows the level directly,
    float voice_ = 0, fast_ = 0, slow_ = 0;    // and the pill with words follows the light of the oscilloscope.
};

}  // namespace cex::hud
