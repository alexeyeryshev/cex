// Bars that move with a voice, for a small surface such as the bar of a recording. The bar in the middle is the voice now,
// and each neighbor is the voice a moment ago, so a syllable starts in the middle and moves to both ends.
//
//     if (meter.feed(rms)) window.redraw();                             // Each new reading. True for a voice while the bars rest.
//     if (meter.step(seconds)) ...                                      // False without a voice. Then only a slow, small wave moves.
//     meter.draw(canvas, { 94, 11, 32, 22 }, { .bars = 7, .width = 2.5f });
#pragma once
#include "canvas.hpp"

#include <array>

namespace cex::ui {

class VoiceMeter {
  public:
    bool feed(float rms) { return input_ = std::isfinite(rms) ? rms : 0, age_ = 0, quiet_ >= past_.size() && target() > 0; }
    bool step(double seconds);
    [[nodiscard]] float level() const { return level_; }  // The voice now, from 0 to 1.
    // The height of bar `i` of `n`, from 0 to 1, for a view with other bars. With `later`, in seconds, a second meter does not move in the same way.
    [[nodiscard]] float bar(int i, int n, bool still, float later = 0) const;

    struct Look {
        int   bars  = 7;
        float width = 2.5f, gap = 2;
        bool  dark  = true;
        bool  still = false;  // Without the small life of its own, for "Reduce motion".
        bool  quiet = false;  // Paler, next to a light that follows the voice too.
    };
    void draw(Canvas & canvas, Rect r, const Look & look) const;

  private:
    static constexpr double kTick = 1.0 / 240;
    void                tick();
    [[nodiscard]] float target() const;  // Of the level, with this reading.
    [[nodiscard]] float ago(double seconds) const;

    // It learns the noise of the room and the peak of the speaker, so a whisper moves the bars as much as a loud voice.
    float                  room_ = -55, peak_ = -30, level_ = 0;
    float                  input_ = 0;
    double                 age_ = 0, rest_ = 0, time_ = 0;
    std::array<float, 128> past_{};
    size_t                 head_ = 0, quiet_ = 128;
};

}  // namespace cex::ui
