// The waveform of a recording: a screen of small dots. Two beams braid and follow the voice, and the dots glow after them.
//
//     DotWave wave;
//     if (wave.step(level, dt, plate.w)) ...            // False: silence. The wave rests, and it needs no more frames.
//     wave.draw(ui.canvas(), plate, { .line = kPearl });
#pragma once
#include "../hud/curves.hpp"
#include "../ui/ui.hpp"

namespace cex {

class DotWave {
  public:
    static constexpr float kHeight = 26, kPitch = 2.6f;  // Points.
    static constexpr float kSilence = 0.001f;            // A lower level counts as no sound.
    static constexpr int   kRows = 9, kMaxColumns = 96;

    // `level` is the loudness of the sound (RMS, 0 to 1), and `dt` is in seconds.
    bool step(float level, float dt, float width);
    struct Look {
        ui::Color line;                // The middle row in silence.
        float     alpha      = 0.28f;  // Of this row.
        bool      from_right = false;  // This end stays in its place when the width changes.
    };
    void draw(ui::Canvas & canvas, ui::Rect plate, const Look & look) const;
    // Somebody speaks now. Without a voice, the wave moves slowly and looks the same with fewer frames.
    [[nodiscard]] bool loud() const { return beams_[0].envelope > 0.02f; }

  private:
    struct Beam {
        static constexpr int  kPast = 160;  // Steps. The voice travels from the center to the ends in this time.
        float                 strength = 1;
        std::array<float, 4>  phase{};
        float                 level = 0, band = 0, energy = 0, envelope = 0, amplitude = 0, speed = 0;
        std::array<ui::Point, kPast> past{};  // The amplitude, and the amplitude of the ripples.
    };
    struct Dot {
        float power = 0, fresh = 0;  // `fresh` is 1 under a beam and 0 where only the glow is left.
    };
    struct Glow {
        float bright = 0, dim = 0;
    };
    template <class T> using Screen = std::array<std::array<T, kRows>, kMaxColumns>;

    float loudness(float level);
    void  tick(float voice);
    void  light(float dt, float width);

    hud::Glide                  presence_;                     // 0: only the middle row.
    float                       peak_ = -30, room_ = -55;      // dB
    float                       rest_ = 0, clock_ = 0, live_ = 0, carrier_ = 0;
    int                         head_ = 0;                     // In the past of both beams.
    std::array<Beam, 2>         beams_{ Beam{ .phase = { 0.1f, 1.7f, 3.3f, 4.6f } }, Beam{ .strength = 0.85f, .phase = { 2.4f, 0.6f, 5.1f, 1.9f } } };
    std::array<Screen<Glow>, 2> glow_{};
    Screen<Dot>                 dots_{};
};

}  // namespace cex
