// The motion of the first-run guide. Everything in the guide is a function of the time, so each moment can be drawn alone.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numbers>

namespace cex::guide {

inline constexpr float kPi = std::numbers::pi_v<float>, kTurn = 2 * kPi;
inline constexpr float kNever = 1e6f;  // A moment that does not come.

inline float clamp01(float x) { return std::clamp(x, 0.f, 1.f); }
// The way from `a` to `b`, 0 to 1: straight, smooth at both ends, or with a soft stop.
inline float ramp(float t, float a, float b) { return clamp01((t - a) / (b - a)); }
inline float smooth(float t) { return t = clamp01(t), t * t * (3 - 2 * t); }
inline float ease_out(float t) { return t = 1 - clamp01(t), 1 - t * t * t; }
inline float square(float x) { return x * x; }

// A spring that starts to move from 0 to 1 at the time 0. `response` is its period, and `bounce` is how far it goes past 1.
inline float spring(float t, float response, float bounce = 0) {
    if (t <= 0) return 0;
    const float omega = kTurn / response, zeta = 1 - bounce, fall = std::exp(-zeta * omega * t);
    if (bounce <= 0) return 1 - fall * (1 + omega * t);
    const float root = std::sqrt(1 - zeta * zeta), swing = omega * root * t;
    return 1 - fall * (std::cos(swing) + zeta / root * std::sin(swing));
}

// Numbers that look random and are the same each time.
inline float noise(float seed, float n) {
    const float v = std::sin(seed * 12.9898f + n * 78.233f) * 43758.547f;
    return v - std::floor(v);
}
inline float pick(float seed, float a, float b) { return std::lerp(a, b, noise(seed, 1.7f)); }

// How a group is drawn: the size changes around a point, then the group moves, then each shape fades.
struct Pose {
    float scale = 1, dx = 0, dy = 0, alpha = 1;
};

}  // namespace cex::guide
