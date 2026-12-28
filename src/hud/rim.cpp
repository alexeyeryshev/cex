#include "rim.hpp"

#include "curves.hpp"

namespace cex::hud {

void RimLight::step(float dt, float level, const Oscilloscope::State & scope, bool words) {
    age_ += dt;
    const float drive = level * (0.17f + 0.83f * level), light = clamp01((std::max(1.18f * scope.spark, 1.12f * scope.level) - 0.035f) / 0.965f);
    pressure_ = chase(pressure_, drive, 0.028f, 0.082f, dt);
    accent_   = chase(accent_, clamp01(2.7f * (drive - pressure_)), 0.013f, 0.070f, dt);
    voice_    = chase(voice_, light, 0.079f, 0.264f, dt);
    fast_     = chase(fast_, light, 0.026f, 0.109f, dt);
    slow_     = chase(slow_, light, 0.224f, 0.464f, dt);

    if (!words) {
        speed_ = chase(speed_, 1.35f + 4.4f * pressure_ + 4.8f * accent_, 0.104f, 0.244f, dt);
        angle_ = wrap(angle_ + speed_ * dt, kTurn);
        dock_  = chase(dock_, 0, 0.164f, dt);
    } else {
        if (!docks_) angle_ = wrap(angle_, kTurn), speed_ = std::max(speed_ + 14, 24.f);
        Glide lap{ angle_, speed_ };
        lap.step(2 * kTurn, 9.6f, dt);
        angle_ = lap.value, speed_ = lap.velocity;
        dock_  = chase(dock_, 1 - smooth(0, 1.85f, std::abs(2 * kTurn - angle_)), 0.059f, 0.124f, dt);
    }
    docks_ = words;
}

RimGlow RimLight::glow(Size pill, const Oscilloscope::State & scope) const {
    const float open = smooth(0, 24, pill.w - pill.h), flash = smooth(0, 0.048f, age_) * (1 - smooth(0.048f, 0.275f, age_));
    float       voice = std::lerp(clamp01(pressure_ + 0.68f * flash), voice_, open);
    if (scope.mode == Mode::processing) voice = std::max(voice, (0.20f + 0.16f * (0.5f + 0.5f * std::sin(5 * scope.elapsed))) * smooth(0, 0.14f, scope.elapsed));
    return { .angle = angle_, .dock = dock_, .voice = voice, .onset = std::lerp(clamp01(accent_ + flash), clamp01(2.15f * (fast_ - 0.52f * slow_)), open) };
}

}  // namespace cex::hud
