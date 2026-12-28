#include "motion.hpp"

#include "curves.hpp"

namespace cex::hud {
namespace {

using Now = Motion::Now;

float decay(float t, float seconds) { return std::exp(-t / seconds); }
float lap(float t, float seconds) { return wrap(t / seconds, 1); }
// The way of a spring from 0 to 1. A damping below 1 swings over the end.
float settle(float t, float omega, float damping = 1) {
    if (damping >= 1) return 1 - std::exp(-omega * t) * (1 + omega * t);
    const float w = omega * std::sqrt(1 - damping * damping);
    return 1 - std::exp(-damping * omega * t) * (std::cos(w * t) + damping * omega / w * std::sin(w * t));
}
float wobble(float t, float hz, float seconds) { return decay(t, seconds) * std::sin(kTurn * hz * t); }

Pose scaled(const Now & n) { return { .sx = n.scale, .sy = n.scale }; }
Pose still(const Now &) { return {}; }

// --- Presets, in the order of `HudMotion` -------------------------------------------------------------------------

constexpr Motion kGlassSonar{
    .exit = 0.140f, .work_exit = 0.165f, .fade = 0.12f, .work_fade = 0.50f,
    .show = [](const Now & n) -> Pose {
        // The rim flashes together with the first pulse of the oscilloscope.
        const float s = settle(n.t, 44), since = n.t - 0.1f;
        return { .sx = 0.92f + 0.08f * s, .sy = 0.94f + 0.06f * s, .flash = since < 0 ? 0 : 0.96f * decay(since, 0.095f), .prism = since < 0 ? 0 : 0.72f * decay(since, 0.115f) };
    },
    .process = [](const Now & n) -> Pose {
        const float in = clamp01(n.t / 0.14f), ring = (1 - smooth(0.78f, 1, in)) * smooth(0, 0.08f, in);
        return { .flash = 0.52f * (1 - decay(n.t, 0.015f)) * decay(n.t, 0.105f), .prism = 0.88f * decay(n.t, 0.155f), .ripple = 1.08f * (1 - in), .ripple_alpha = 0.92f * ring };
    },
    .leave = [](const Now & n) -> Pose {
        const float k = clamp01(n.t / (n.after_work ? 0.165f : 0.14f)), e = k * k * (2.5f - 1.5f * k);
        if (!n.after_work) return { .sx = 1 - 0.24f * e, .sy = 1 - 0.20f * e, .alpha = 1 - smooth(0.015f, 0.138f, n.t) };
        return { .sx = 1 - 0.44f * e, .sy = 1 - 0.36f * e, .alpha = 1 - smooth(0.075f, 0.162f, n.t), .prism = 0.32f * (1 - smooth(0, 0.11f, n.t)) };
    },
};
constexpr Motion kGlassMelt{
    .start_width = 38, .work = { 26 }, .exit = 0.18f, .fade = 0.50f,
    .show = [](const Now & n) -> Pose {
        const float s = 0.94f + 0.06f * settle(n.t, 36);
        return { .sx = s, .sy = s };
    },
    .process = still,
    // The width closes like a zip. Then the small rest goes out.
    .leave = [](const Now & n) -> Pose {
        const float k = clamp01((n.t - 0.095f) / 0.085f), s = 1 - 0.42f * k * k;
        return { .sx = s, .sy = s, .alpha = 1 - smooth(0.095f, 0.178f, n.t) };
    },
};
constexpr Motion kGlassTuck{
    .work_width = 68, .work = { 32 }, .exit = 0.165f, .fade = 0.12f,
    .show = [](const Now & n) -> Pose {
        const float s = settle(n.t, 34);
        return { .sx = 0.93f + 0.07f * s, .sy = 0.94f + 0.06f * s, .dy = 6 * (1 - s) };
    },
    .process = still,
    .leave = [](const Now & n) -> Pose {
        const float e = smooth(0, 0.165f, n.t);
        return { .sx = 1 - 0.20f * e, .sy = 1 - 0.16f * e, .dy = 8 * e, .alpha = 1 - smooth(0.015f, 0.162f, n.t) };
    },
};
constexpr Motion kOrb{
    .start_width = 0, .work_width = 0, .width = { 32, 0.74f }, .work = { 40, 0.76f }, .exit = 0.145f, .work_exit = 0.230f, .fade = 0.14f, .work_fade = 0.37f,
    .show = scaled,
    .process = [](const Now & n) -> Pose { return { .sx = n.scale, .sy = n.scale, .comet = lap(n.t, 0.58f), .comet_alpha = 0.78f * smooth(0, 0.045f, n.t) }; },
    .leave = [](const Now & n) -> Pose {
        const float e = clamp01(n.t / 0.145f), s = 1 - 0.44f * smooth(0.08f, 0.23f, n.t);
        if (!n.after_work) return { .sx = 1 - 0.20f * e * e, .sy = 1 - 0.16f * e * e, .alpha = 1 - smooth(0.015f, 0.14f, n.t) };
        return { .sx = s, .sy = s, .alpha = 1 - smooth(0.085f, 0.225f, n.t), .comet = lap(n.t, 0.58f), .comet_alpha = 0.65f * (1 - smooth(0.01f, 0.12f, n.t)) };
    },
};
constexpr Motion kComet{
    .width = { 28, 0.68f }, .work = { 32, 0.65f },
    .show = [](const Now & n) -> Pose {
        const float s = settle(n.t, 28, 0.58f);
        return { .sx = 0.80f + 0.20f * s, .sy = 0.84f + 0.16f * s, .flash = 0.95f * (1 - decay(n.t, 0.02f)) * decay(n.t, 0.115f) };
    },
    .process = [](const Now & n) -> Pose {
        const float w = wobble(n.t, 5.8f, 0.075f);
        return { .sx = 1 + 0.025f * w, .sy = 1 - 0.045f * w, .flash = 0.42f * decay(n.t, 0.09f), .comet = lap(n.t, 0.72f), .comet_alpha = 0.92f * smooth(0, 0.035f, n.t) };
    },
    .leave = scaled,
};
constexpr Motion kHeartbeat{
    .width = { 28, 0.68f }, .work = { 36, 0.54f }, .exit = 0.185f, .fade = 0.14f,
    .show = [](const Now & n) -> Pose {
        const float s = settle(n.t, 32, 0.46f);
        return { .sx = 0.86f + 0.14f * s, .sy = 1.12f - 0.12f * s, .flash = 0.88f * decay(n.t, 0.075f) };
    },
    .process = [](const Now & n) -> Pose {
        constexpr float kBeat = 0.5f;
        const float     since = wrap(n.t, kBeat), first = wobble(n.t, 6.8f, 0.08f), part = since / kBeat;
        const float     next = n.t < kBeat ? 0 : wobble(since, 9, 0.048f), light = n.t < kBeat ? 0 : 0.28f * decay(since, 0.06f);
        return { .sx = 1 + 0.048f * first + 0.016f * next, .sy = 1 - 0.105f * first - 0.032f * next, .flash = 0.62f * decay(n.t, 0.085f) + light,
                 .glints = 1 - clamp01(part / 0.42f), .glints_alpha = 0.65f * (1 - smooth(0.28f, 0.45f, part)) };
    },
    .leave = [](const Now & n) -> Pose {
        const float k = clamp01(n.t / 0.185f), e = k * k * (2.2f - 1.2f * k);
        return { .sx = 1 - 0.50f * e, .sy = 1 - 0.44f * e, .alpha = 1 - smooth(0.03f, 0.18f, n.t) };
    },
};
// A picture tube: it opens from a line, and it closes to a line and then to a point.
constexpr Motion kCathode{
    .width = { 28, 0.68f }, .work = { 28, 0.90f }, .exit = 0.19f, .fade = 0.62f, .fade_end = 0.84f,
    .show = [](const Now & n) -> Pose {
        return { .sx = 1.04f - 0.04f * settle(n.t, 30), .sy = 0.28f + 0.72f * settle(n.t, 38, 0.62f), .flash = 0.85f * decay(n.t, 0.075f),
                 .reveal = std::min(0.18f + 9.5f * n.t, 2.f), .filament = 0.72f * (1 - smooth(0.015f, 0.095f, n.t)) };
    },
    .process = [](const Now & n) -> Pose { return { .flash = 0.40f * decay(n.t, 0.1f), .scan = 2 * lap(n.t, 0.52f) - 1, .scan_alpha = 0.78f * smooth(0, 0.04f, n.t) }; },
    .leave = [](const Now & n) -> Pose {
        const float a = clamp01(n.t / 0.075f), b = clamp01((n.t - 0.075f) / 0.07f), alpha = 1 - smooth(0.12f, 0.15f, n.t);
        return { .sx = std::max(1 - 0.96f * b * b, 0.03f), .sy = std::max(1 - 0.94f * a * a, 0.06f), .alpha = alpha, .flash = 0.72f * a * a * (1 - 0.6f * b * b),
                 .filament = alpha * smooth(0.03f, 0.075f, n.t), .afterglow = smooth(0.1f, 0.14f, n.t) * (1 - smooth(0.14f, 0.19f, n.t)) };
    },
};
constexpr Motion kSonar{
    .width = { 28, 0.68f }, .work = { 32, 0.65f },
    .show = [](const Now & n) -> Pose {
        const float s = settle(n.t, 28, 0.62f), r = 6.2f * n.t / 1.25f;
        return { .sx = 0.84f + 0.16f * s, .sy = 0.86f + 0.14f * s, .flash = 0.78f * smooth(0.05f, 0.14f, n.t) * decay(std::max(n.t - 0.12f, 0.f), 0.11f), .ripple = 1.25f * r, .ripple_alpha = 0.90f * std::max(1 - r, 0.f) };
    },
    .process = [](const Now & n) -> Pose {
        const float k = lap(n.t, 0.56f);
        return { .flash = 0.35f * decay(n.t, 0.09f) + 0.28f * (1 - smooth(0.65f, 1, k)) * smooth(0.55f, 0.72f, k), .ripple = 1.15f * k, .ripple_alpha = 0.85f * (1 - 0.65f * k) };
    },
    .leave = scaled,
};
constexpr Motion kPrism{
    .width = { 28, 0.68f }, .work = { 32, 0.65f },
    .show = [](const Now & n) -> Pose {
        const float s = settle(n.t, 30, 0.56f);
        return { .sx = 0.82f + 0.18f * s, .sy = 0.84f + 0.16f * s, .flash = 0.85f * decay(n.t, 0.1f), .prism = decay(n.t, 0.18f), .glints = clamp01(n.t / 0.18f), .glints_alpha = 0.75f * (1 - smooth(0.10f, 0.22f, n.t)) };
    },
    .process = [](const Now & n) -> Pose {
        const float k = lap(n.t, 0.62f), wave = 0.5f - 0.5f * std::cos(k * kTurn);
        return { .flash = 0.45f * decay(n.t, 0.11f) + 0.22f * wave, .prism = 0.90f * (0.45f + 0.55f * wave), .comet = k, .comet_alpha = 0.68f };
    },
    .leave = [](const Now & n) -> Pose {
        const float k = clamp01(n.t / 0.155f), rest = 1 - k;
        return { .sx = 1 - 0.16f * k * k, .sy = 1 - 0.24f * k * k, .alpha = 1 - smooth(0.25f, 1, k), .flash = 0.50f * rest, .prism = 0.85f * rest, .glints = rest, .glints_alpha = 0.55f * rest };
    },
};
constexpr Motion kAperture{
    .start_width = 38, .work_width = 68, .width = { 34, 0.72f }, .work = { 34, 0.72f }, .exit = 0.165f, .fade = 0.62f, .fade_end = 0.84f,
    .show = [](const Now & n) -> Pose { return { .flash = 0.60f * decay(n.t, 0.11f), .glints = 0.92f * smooth(0, 0.2f, n.t), .glints_alpha = 0.72f * (1 - smooth(0.14f, 0.24f, n.t)) }; },
    .process = [](const Now & n) -> Pose {
        const float breath = 0.5f + 0.5f * std::sin(n.t * kTurn * 1.6f);
        return { .sx = 1 + 0.015f * breath, .sy = 1 - 0.015f * breath, .flash = 0.48f * decay(n.t, 0.09f) + 0.14f * breath, .filament = 0.55f * smooth(0, 0.06f, n.t) };
    },
    .leave = [](const Now & n) -> Pose {
        const float k = clamp01(n.t / 0.165f);
        return { .sx = std::max(1 - 0.88f * k * k, 0.12f), .sy = std::max(1 - 0.82f * k * k, 0.18f), .alpha = 1 - smooth(0.55f, 1, k), .flash = 0.55f * (1 - k), .afterglow = smooth(0.55f, 0.78f, k) * (1 - smooth(0.78f, 1, k)) };
    },
};
constexpr Motion kPendulum{
    .start_width = 70, .width = { 30, 0.56f }, .work = { 32, 0.65f },
    .show    = [](const Now & n) -> Pose { return { .flash = 0.72f * decay(n.t, 0.09f) }; },
    .process = [](const Now & n) -> Pose { return { .flash = 0.36f * decay(n.t, 0.09f), .scan = 0.88f * std::sin(n.t * kTurn * 1.25f), .scan_alpha = 0.75f * smooth(0, 0.04f, n.t) }; },
    .leave = [](const Now & n) -> Pose {
        const float k = clamp01(n.t / 0.175f);
        return { .sx = 1 - 0.22f * k * k, .sy = 1 - 0.12f * k * k, .alpha = 1 - smooth(0.20f, 1, k), .flash = 0.35f * (1 - k) };
    },
};
constexpr Motion kQuiet{ .width = { 24 }, .work = { 24 }, .show = scaled, .process = scaled, .leave = scaled };

constexpr const Motion * kMotions[] = { &kGlassSonar, &kGlassMelt, &kGlassTuck, &kOrb, &kComet, &kHeartbeat, &kCathode, &kSonar, &kPrism, &kAperture, &kPendulum, &kQuiet };

}  // namespace

const Motion & motion(HudMotion m) { return *kMotions[std::to_underlying(m)]; }

}  // namespace cex::hud
