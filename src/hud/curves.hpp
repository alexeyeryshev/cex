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

// A value that moves to a target like a spring without a bounce. The result does not depend on the size of the time step.
struct Glide {
    float value = 0, velocity = 0;
    // Returns false when the value rests at the target.
    bool step(float target, float omega, float dt) {
        const float d = value - target, c = velocity + omega * d, e = std::exp(-omega * dt);
        value    = target + (d + c * dt) * e;
        velocity = (velocity - omega * c * dt) * e;
        if (std::abs(value - target) >= 0.002f || std::abs(velocity) >= 0.05f) return true;
        *this = { target };
        return false;
    }
};

}  // namespace cex::hud
