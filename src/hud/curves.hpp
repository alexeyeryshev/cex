// Small functions that move values over time.
#pragma once
#include <algorithm>
#include <cmath>
#include <numbers>

namespace cex::hud {

inline constexpr float kPi = std::numbers::pi_v<float>, kTurn = 2 * kPi;

inline float clamp01(float x) { return std::clamp(x, 0.f, 1.f); }
// 0 before `from`, 1 after `to`, and a smooth way between them.
inline float smooth(float from, float to, float x) { return x = clamp01((x - from) / (to - from)), x * x * (3 - 2 * x); }
inline float wrap(float x, float period) { return x - std::floor(x / period) * period; }

// Moves a value to a target. It makes 63 % of the way in `seconds`.
inline float chase(float value, float target, float seconds, float dt) { return target + (value - target) * std::exp(-dt / seconds); }
// The same, with one time for the way up and another time for the way down.
inline float chase(float value, float target, float up, float down, float dt) { return chase(value, target, target > value ? up : down, dt); }

// How a spring moves: its speed in radians for each second, and how far it goes past its target. 0 is not at all.
struct Swing {
    float omega, bounce;
    constexpr Swing(float o, float b = 0) : omega(o), bounce(b) {}
};
constexpr Swing swing(float seconds, float bounce = 0) { return { kTurn / seconds, bounce }; }  // `seconds` is the time of one full swing.

// A value that moves to a target like a spring. The result does not depend on the size of the time step.
struct Glide {
    float value = 0, velocity = 0;
    // Returns false when the value rests at the target. `rest` is a distance that nobody sees.
    bool step(float target, Swing s, float dt, float rest = 0.002f) {
        const float slow = s.omega * (1 - s.bounce), d = value - target, e = std::exp(-slow * dt), push = velocity + slow * d;
        if (s.bounce <= 0) {
            value    = target + (d + push * dt) * e;
            velocity = (velocity - slow * push * dt) * e;
        } else {
            const float turn = std::sqrt(s.omega * s.omega - slow * slow), sine = std::sin(turn * dt), cosine = std::cos(turn * dt);
            value    = target + (d * cosine + push / turn * sine) * e;
            velocity = (velocity * cosine - (d * turn + slow * push / turn) * sine) * e;
        }
        if (std::abs(value - target) >= rest || std::abs(velocity) >= 25 * rest) return true;
        *this = { target };
        return false;
    }
};

}  // namespace cex::hud
