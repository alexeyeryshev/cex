// The motion of the waveform: two beams that braid and follow the voice, on a screen of dots that glow for a moment.
//
//   Oscilloscope scope;
//   scope.preset = HudMotion::comet;
//   bool moves = scope.step(dt, Mode::listening, loudness.step(block.rms, block_seconds));
//   Pose pose = scope.pose();     // How the pill looks now.
//   scope.dots();  scope.beam(0, x);
//
// The simulation runs in steps of 1/240 s, so each frame rate shows the same motion.
#pragma once
#include <array>

#include "motion.hpp"

namespace cex::hud {

// The level of the voice, 0 to 1. It learns the noise of the room and the usual loudness of the voice, so a quiet microphone moves the wave as much
// as a loud one.
class Loudness {
  public:
    float step(float rms, float dt);

  private:
    float peak_ = -30, room_ = -55;  // dB
};

class Oscilloscope {
  public:
    static constexpr int   kColumns = 43, kRows = 9;
    static constexpr float kPitch = 2.6f, kWidth = 112;  // Points between two dots, and the width of the pill during the recording.

    struct Dot {
        float light = 0, fresh = 0;  // `fresh` is 1 under a beam and 0 where only the afterglow is left.
    };
    struct Point {
        float y = 0, light = 0;  // `y` is the distance from the center in rows.
    };
    struct State {
        Mode  mode    = Mode::hidden;
        float elapsed = 1;                    // Seconds in this mode.
        bool  after_work = false;             // Hidden after the processing.
        float width = kWidth, opacity = 0, scale = 0.9f;
        float live = 0, work = 0, error = 0;  // The part of each color.
        float level = 0, energy = 0;          // The voice now, and in the last seconds.
        float glow = 0, spark = 0;            // The slow and the fast light of the voice.
    };

    HudMotion preset = HudMotion::glass_sonar;
    float     height = 28;

    // Moves the time forward. `dots` says that somebody draws `dots()`. Returns false when the pill is hidden and rests.
    bool step(float dt, Mode mode, float level, bool dots = true);
    Pose pose() const;
    const State & state() const { return state_; }
    const std::array<std::array<Dot, kRows>, kColumns> & dots() const { return dots_; }
    // One of the two beams, `x` points from the center. The beam is dark at the ends of the pill, and `feather` points wide it gets its full light.
    Point beam(int index, float x, float feather = 13) const;

  private:
    struct Beam {
        static constexpr int kPast = 72;  // Steps of 1/240 s. The wave travels from the center to the ends in this time.
        struct Past {
            float amplitude = 0, detail = 0;
        };
        float level = 0, reservoir = 0, energy = 0, band = 0;
        float envelope = 0, amplitude = 0, speed = 0;
        float spark = 0, embers = 0;
        std::array<float, 4>    angles{};
        std::array<Past, kPast> past{};
        int                     head = 0;

        void step(float voice, float live, float dt);
        Past before(float seconds) const;
    };
    using Screen = std::array<std::array<float, kRows>, kColumns>;

    bool gone() const;
    void enter(Mode mode, float level);
    void tick(float level);
    void light_dots(float dt);

    State state_;
    float rest_ = 0, clock_ = 0;  // Time for the next step, and since the start.
    float width_speed_ = 0, opacity_speed_ = 0, scale_speed_ = 0;
    float carrier_ = 0, flow_ = 0, flow_part_ = 0;
    bool  pulsed_ = false, odd_ = false;
    std::array<Beam, 2>   beams_{ Beam{}, Beam{ .angles = { 1.7f, 3.1f, 0.9f, 4.4f } } };
    std::array<Screen, 2> bright_{}, dim_{};  // The afterglow of each beam: a short one and a long one.
    std::array<std::array<Dot, kRows>, kColumns> dots_{};
};

// A voice for previews: phrases of 1.7 s with syllables and pauses.
float demo_voice(float seconds);

}  // namespace cex::hud
