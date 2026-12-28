#include "oscilloscope.hpp"

#include <ranges>

#include "curves.hpp"

namespace cex::hud {
namespace {

constexpr float kStep = 1 / 240.f;
constexpr float kTurns = 1.6f;                                // Turns of the braid from one end of the pill to the other.
constexpr float kMiddle = (Oscilloscope::kRows - 1) / 2.f, kReach = kMiddle - 0.55f;  // Rows.
constexpr float kFlowGap = 53.2f, kFlowSpeed = kFlowGap / 1.1f;  // Lights that move through the pill during the processing.

struct Spring {
    float omega, damping = 1;
    void  step(float & x, float & speed, float target) const {
        speed += ((target - x) * omega * omega - 2 * damping * omega * speed) * kStep;
        x += speed * kStep;
    }
};

}  // namespace

float Loudness::step(float rms, float dt) {
    const float db = std::max(20 * std::log10(std::max(rms, 0.f) + 1e-6f), -120.f);
    dt    = std::clamp(dt, 1e-4f, 0.1f);
    room_ = chase(room_, db, 6, 0.3f, dt);
    const float room = std::max(room_, -60.f);
    peak_ = std::max(db > peak_ ? chase(peak_, db, 0.04f, dt) : chase(peak_, room + 16, 3, dt), room + 16);
    const float low = std::max(room + 5, peak_ - 24);
    return clamp01((db - low) / std::max(peak_ - low, 1.f));
}

float demo_voice(float seconds) {
    constexpr float kPhrase = 2.4f, kSpoken = 1.7f;
    const float     phrase = std::floor(seconds / kPhrase), t = seconds - phrase * kPhrase;
    if (t > kSpoken) return 0.04f;
    const float shape    = std::pow(std::max(std::sin(kPi * t / kSpoken), 0.f), 0.4f);
    const float syllable = std::pow(0.5f + 0.5f * std::sin(kTurn * (4.3f + 0.6f * std::sin(phrase * 1.7f)) * t + phrase), 1.6f);
    const float stress   = 0.75f + 0.25f * std::sin(kTurn * 1.1f * t + 2 * phrase);
    return clamp01(0.08f + 0.82f * shape * syllable * stress);
}

// --- One beam ----------------------------------------------------------------------------------------------------

void Oscilloscope::Beam::step(float voice, float live, float dt) {
    level     = chase(level, voice, 0.012f, 0.080f, dt);
    reservoir = std::max(reservoir + (1.75f * level * level - reservoir / 1.8f) * dt, 0.f);
    energy    = 1 - std::exp(-1.45f * reservoir);
    band      = chase(band, voice, 0.025f, 0.14f, dt);
    envelope  = chase(envelope, level, 0.010f, 0.12f, dt);
    Spring{ kTurn * 11.5f, 0.52f }.step(amplitude, speed, envelope);
    spark  = chase(spark, level, 0.045f, 0.13f, dt);
    embers = chase(embers, level, 0.15f, 0.70f, dt);
    const float pace = kTurn * dt * (0.6f + 1.1f * clamp01(1.6f * envelope));
    for (auto [p, rate] : std::views::zip(angles, std::array{ 0.80f, 1.25f, 1.85f, 2.60f })) p = wrap(p + pace * rate, kTurn);
    const float now = std::max(amplitude, 0.f) * live;
    past[head] = { now, now * (0.35f + 0.65f * band / (band + 0.06f)) };
    head       = (head + 1) % kPast;
}

Oscilloscope::Beam::Past Oscilloscope::Beam::before(float seconds) const {
    const float steps = std::clamp(seconds / kStep, 0.f, kPast - 2.f), part = steps - std::floor(steps);
    const Past &a = past[(head + 2 * kPast - 1 - int(steps)) % kPast], &b = past[(head + 2 * kPast - 2 - int(steps)) % kPast];
    return { std::lerp(a.amplitude, b.amplitude, part), std::lerp(a.detail, b.detail, part) };
}

Oscilloscope::Point Oscilloscope::beam(int index, float x, float feather) const {
    const Beam & b    = beams_[index];
    const float  half = std::max(state_.width, height) / 2, own = std::abs(x), part = (x + half) / (2 * half);
    if (own > half) return {};
    const float ends = smooth(1.5f, feather, half - own), near = 1 - 0.8f * smooth(14, std::max(half, 14.1f), own);
    const auto [amplitude, detail] = b.before(own / 225);  // The voice travels from the center to the ends.
    float ripple = 0;
    for (auto [turns, gain, angle] : std::views::zip(std::array{ 1.4f, 2.4f, 3.8f, 5.6f }, std::array{ 0.55f, 0.42f, 0.30f, 0.20f }, b.angles))
        ripple += gain * std::sin(kTurn * turns * part - angle);

    const float work  = state_.mode == Mode::processing ? smooth(0, 0.35f, state_.elapsed) : 0, away = wrap(x - flow_ + kFlowGap / 2, kFlowGap) - kFlowGap / 2;
    const float flow  = work > 0 ? 0.9f * work * std::exp(-away * away / 49) : 0;
    const float rest  = (0.55f + 0.35f * (0.5f + 0.5f * std::sin(clock_ * kTurn / 5.5f))) * (0.40f + 0.60f * state_.live) * (1 + 1.6f * work);  // It breathes in silence.
    const float braid = (rest + flow + 0.55f * kReach * amplitude * near) * std::sin(kTurn * kTurns * part - carrier_);
    const float y     = kReach * std::tanh((braid + 0.70f * kReach * detail * ripple * near) / kReach) * ends;
    const float light = (0.32f + 0.68f * clamp01(1.8f * amplitude)) * (0.35f + 0.65f * ends) + flow;
    return { index ? y : -y, light * (0.14f + 0.86f * ends) };
}

// --- The pill ----------------------------------------------------------------------------------------------------

bool Oscilloscope::gone() const {
    const Motion & m = motion(preset);
    if (state_.mode != Mode::hidden) return false;
    return m.exit > 0 ? state_.elapsed >= (state_.after_work ? m.work_exit : m.exit) : state_.opacity <= 0.004f || state_.elapsed >= 0.35f;
}

Pose Oscilloscope::pose() const {
    if (gone()) return { .alpha = 0 };
    const Motion & m = motion(preset);
    const auto     curve = state_.mode == Mode::hidden ? m.leave : state_.mode == Mode::processing ? m.process : m.show;
    Pose           pose = curve({ state_.elapsed, state_.scale, state_.after_work });
    pose.alpha = std::min(pose.alpha, state_.opacity);
    return pose;
}

void Oscilloscope::enter(Mode mode, float level) {
    const Motion & m = motion(preset);
    State &        s = state_;
    if (s.mode == Mode::hidden) {
        if (s.opacity <= 0.004f) {  // Nothing of the last dictation can show.
            const float width = mode == Mode::processing ? m.work_width : m.start_width;
            s = { .width = width > 0 ? width : height, .scale = 0.92f, .live = s.live, .work = mode == Mode::processing ? 1.f : 0.f, .error = mode == Mode::error ? 1.f : 0.f };
            width_speed_ = opacity_speed_ = scale_speed_ = 0;
            for (Beam & b : beams_) b.past = {};
        }
        pulsed_ = false;
        if (mode == Mode::listening) {
            s.live = std::max(s.live, 0.80f);
            // The wave moves in the first frame if the user speaks already.
            if (const float voice = clamp01(1.45f * level); voice > 0.05f) {
                for (auto [b, first] : std::views::zip(beams_, std::array{ 0.75f, 0.64f })) {
                    b.level    = std::max(b.level, voice * first);
                    b.envelope = std::max(b.envelope, voice * (first - 0.045f));
                }
            }
        }
    }
    if (mode == Mode::processing) flow_ = -s.width / 2 - 4;
    s.after_work = s.mode == Mode::processing && mode == Mode::hidden;
    s.mode       = mode;
    s.elapsed    = 0;
}

bool Oscilloscope::step(float dt, Mode mode, float level, bool dots) {
    if (mode != state_.mode) enter(mode, level);
    for (rest_ += std::clamp(dt, 0.f, 0.05f); rest_ >= kStep; rest_ -= kStep) {
        tick(mode == Mode::listening ? level : 0);
        if (odd_ = !odd_; !odd_ && dots) light_dots(2 * kStep);
    }
    if (!gone()) return true;
    state_.opacity = 0;
    return false;
}

void Oscilloscope::tick(float level) {
    const Motion & m = motion(preset);
    State &        s = state_;
    const bool     hidden = s.mode == Mode::hidden, work = s.mode == Mode::processing, error = s.mode == Mode::error;
    const float    voice = error ? 0.42f : clamp01(1.45f * level);

    s.live = chase(s.live, s.mode == Mode::listening || error, 0.015f, 0.18f, kStep);
    if (!hidden) {  // The color stays while the pill fades.
        s.work  = chase(s.work, work, 0.12f, kStep);
        s.error = chase(s.error, error, 0.13f, kStep);
    }
    beams_[0].step(voice, s.live, kStep);
    beams_[1].step(voice * 0.85f, s.live, kStep);
    s.elapsed += kStep;
    clock_ += kStep;

    if (s.mode == Mode::listening && !pulsed_ && s.elapsed >= 0.1f) {  // One pulse says: the microphone works.
        pulsed_ = true;
        struct Pulse {
            float level, envelope, amplitude, speed, spark;
        };
        for (auto [b, p] : std::views::zip(beams_, std::array{ Pulse{ 0.74f, 0.629f, 0.5032f, 5.5f, 0.85f }, Pulse{ 0.6364f, 0.5624f, 0.4292f, 4.6f, 0.75f } })) {
            b.level     = std::max(b.level, p.level);
            b.envelope  = std::max(b.envelope, p.envelope);
            b.amplitude = std::max(b.amplitude, p.amplitude);
            b.speed     = std::max(b.speed, p.speed);
            b.spark     = std::max(b.spark, p.spark);
        }
    }
    s.level  = beams_[0].level;
    s.energy = beams_[0].energy;
    s.spark  = beams_[0].spark;
    s.glow   = 0;
    for (const Beam & b : beams_) s.glow += 0.5f * s.live * std::clamp(std::max(0.8f * (b.spark - 0.25f), 0.f) + 0.42f * b.embers + 0.2f * b.energy, 0.f, 1.15f);

    flow_part_ = chase(flow_part_, work, 0.25f, kStep);
    if (work) flow_ += kFlowSpeed * kStep;
    const float boost = work && preset == HudMotion::cathode ? 1 + 2.4f * std::exp(-s.elapsed / 0.26f) : 1;
    const float turns = std::lerp(0.14f + 0.22f * s.energy, kFlowSpeed * kTurns / std::max(s.width, 1.f), flow_part_) * boost;
    carrier_          = wrap(carrier_ + kTurn * turns * kStep, kTurn);

    // Two presets change the width while they leave: one closes like a zip, and the other completes its circle.
    const bool zip = hidden && preset == HudMotion::glass_melt, circle = s.after_work && preset == HudMotion::orb;
    const auto spring = zip ? Motion::Spring{ 38 } : work || circle ? m.work : m.width;
    const float width = zip ? 22 : work || circle ? (m.work_width > 0 ? m.work_width : height) : hidden ? s.width : kWidth;
    Spring{ spring.omega, spring.damping }.step(s.width, width_speed_, width);

    if (!hidden) {
        Spring{ 54 }.step(s.opacity, opacity_speed_, 1);
        Spring{ 30, 0.96f }.step(s.scale, scale_speed_, 1);
    } else if (m.exit > 0) {
        const float time = s.after_work ? m.work_exit : m.exit, from = s.after_work ? m.work_fade : m.fade;
        s.opacity      = s.elapsed >= time ? 0 : 1 - smooth(time * from, time * m.fade_end, s.elapsed);
        opacity_speed_ = 0;
    } else {
        Spring{ 30 }.step(s.opacity, opacity_speed_, 0);
        Spring{ 26 }.step(s.scale, scale_speed_, 0.90f);
    }
    s.opacity = clamp01(s.opacity);
    s.scale   = std::clamp(s.scale, 0.85f, 1.05f);
}

// --- The dots ----------------------------------------------------------------------------------------------------

void Oscilloscope::light_dots(float dt) {
    constexpr int   kParts = 3, kLast = (kColumns - 1) * kParts;  // The beam is a line with three parts for each column.
    constexpr float kPart = 1.f / kParts;
    std::array<std::array<Point, kLast + 1>, 2> lines;
    for (int k = 0; k < 2; ++k) {
        auto & line = lines[k];
        for (int i = 0; i <= kLast; ++i) line[i] = beam(k, (float(i) * kPart - kColumns / 2) * kPitch);
        // The beam moves faster where it is steep, so it gives less light there.
        for (int i = 0; i <= kLast; ++i) {
            const float slope = (line[std::min(i + 1, kLast)].y - line[std::max(i - 1, 0)].y) * kParts / 2;
            line[i].light *= 0.45f + 0.55f / std::sqrt(1 + 0.22f * slope * slope);
        }
    }

    const float bright_left = std::exp(-dt / 0.15f), dim_left = std::exp(-dt / 0.60f);
    for (int column = 0; column < kColumns; ++column) {
        std::array<float, kRows> now{}, all{}, dark;
        dark.fill(1);
        for (int k = 0; k < 2; ++k) {
            // The square of the distance from each dot to the line, and the light of the line there.
            std::array<float, kRows> nearest, light;
            nearest.fill(1e9f);
            light.fill(0);
            for (int i = std::max(column - 3, 0) * kParts; i < std::min((column + 3) * kParts, kLast); ++i) {
                const Point &a = lines[k][i], &b = lines[k][i + 1];
                const float  dy = b.y - a.y, px = float(column) - float(i) * kPart, scale = 1 / (kPart * kPart + dy * dy);
                for (int row = 0; row < kRows; ++row) {
                    const float py = float(row) - kMiddle - a.y, t = std::clamp((px * kPart + py * dy) * scale, 0.f, 1.f);
                    const float ex = px - t * kPart, ey = py - t * dy, d = ex * ex + ey * ey;
                    light[row]   = d < nearest[row] ? a.light : light[row];
                    nearest[row] = std::min(d, nearest[row]);
                }
            }
            for (int row = 0; row < kRows; ++row) {
                const float d = nearest[row], core = d > 2.25f ? 0 : std::exp(-4 * d), halo = d > 12.25f ? 0 : 0.5f * std::exp(-1.25f * std::sqrt(d));
                float &     bright = bright_[k][column][row], &dim = dim_[k][column][row];
                bright = std::max(bright * bright_left, core * light[row]);
                dim    = std::max(dim * dim_left, core * light[row]);
                const float beam = std::min(core + halo, 1.2f) * light[row], glow = std::max({ beam, bright, 0.55f * dim });
                now[row] += beam;
                all[row] += glow;
                dark[row] *= 1 - clamp01(glow);
            }
        }
        for (int row = 0; row < kRows; ++row) dots_[column][row] = { 1 - dark[row], clamp01(now[row] / std::max(all[row], 1e-4f)) };
    }
}

}  // namespace cex::hud
