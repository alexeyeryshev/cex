// Bars that move with a voice, for a small surface such as the bar of a recording. The bar in the middle is the voice now,
// and each neighbor is the voice a moment ago, so a syllable starts in the middle and moves to both ends.
//
//     meter.feed(rms);                                                  // Each new reading.
//     if (meter.step(seconds)) ...                                      // False if nothing moves: no need to draw.
//     meter.draw(canvas, { 94, 11, 32, 22 }, { .bars = 7, .width = 2.5f });
#pragma once
#include "canvas.hpp"

#include <array>

namespace cex::ui {

class VoiceMeter {
  public:
    void feed(float rms) { input_ = std::isfinite(rms) ? rms : 0, age_ = 0; }
    bool step(double seconds);
    [[nodiscard]] float level() const { return level_; }  // The voice now, from 0 to 1.

    struct Look {
        int   bars  = 7;
        float width = 2.5f, gap = 2;
        bool  dark  = true;
        bool  still = false;  // Without the small life of its own, for "Reduce motion".
    };
    void draw(Canvas & canvas, Rect r, const Look & look) const;

  private:
    static constexpr double kTick = 1.0 / 240;
    void                tick();
    [[nodiscard]] float ago(double seconds) const;

    // It learns the noise of the room and the peak of the speaker, so a whisper moves the bars as much as a loud voice.
    float                  room_ = -55, peak_ = -30, level_ = 0;
    float                  input_ = 0;
    double                 age_ = 0, rest_ = 0, time_ = 0;
    std::array<float, 128> past_{};
    size_t                 head_ = 0, quiet_ = 128;
};

}  // namespace cex::ui
