#include "wave.hpp"

#include <ranges>

namespace cex {
namespace {

using ui::Point, hud::chase, hud::clamp01, hud::kTurn, hud::smooth;

constexpr float kStep = 1 / 240.f;
constexpr float kMiddle = (DotWave::kRows - 1) / 2.f, kReach = kMiddle - 0.55f;  // Rows.
constexpr int   kParts = 3;                                                      // Of a beam between two columns.
constexpr auto  kPearlCore = ui::rgb(0xfaf5eb);
// The ripples on a beam: turns on the whole width, strength, and turns in a second.
constexpr std::array kRipples{ std::array{ 1.4f, 0.55f, 0.80f }, std::array{ 2.4f, 0.42f, 1.25f }, std::array{ 3.8f, 0.30f, 1.85f }, std::array{ 5.6f, 0.20f, 2.60f } };

}  // namespace

// The voice against the noise of the room, from 0 to 1. A quiet microphone moves the wave as much as a loud one.
float DotWave::loudness(float level) {
    const float db = std::max(20 * std::log10(level + 1e-6f), -120.f);
    room_ = chase(room_, db, 6, 0.3f, kStep);
    const float room = std::max(room_, -60.f);
    peak_ = chase(peak_, std::max(db, room + 16), 0.04f, 3, kStep);
    const float low = std::max(room + 5, peak_ - 24);
    return clamp01((db - low) / std::max(peak_ - low, 1.f));
}

void DotWave::tick(float voice) {
    live_ = chase(live_, 1, 0.55f, kStep);
    clock_ += kStep;
    for (Beam & b : beams_) {
        const float now = voice * b.strength;
        b.level = chase(b.level, now, 0.035f, 0.095f, kStep);
        b.band = chase(b.band, now, 0.025f, 0.14f, kStep);
        b.envelope = chase(b.envelope, b.level, 0.022f, 0.15f, kStep);
        b.energy += (1.75f * b.level * b.level - b.energy / 1.8f) * kStep;
        constexpr float kOmega = kTurn * 6.5f;
        b.speed += (kOmega * kOmega * (b.envelope - b.amplitude) - 2 * 0.52f * kOmega * b.speed) * kStep;
        b.amplitude += b.speed * kStep;
        const float pace = kTurn * kStep * (0.6f + 1.1f * clamp01(1.6f * b.envelope));
        for (auto [phase, ripple] : std::views::zip(b.phase, kRipples)) phase = std::fmod(phase + pace * ripple[2], kTurn);
        const float amplitude = std::max(b.amplitude, 0.f) * live_;
        b.past[head_] = { amplitude, amplitude * (0.35f + 0.65f * b.band / (b.band + 0.06f)) };
    }
    head_ = (head_ + 1) % Beam::kPast;
    const float energy = 1 - std::exp(-1.45f * beams_[0].energy);
    carrier_ = std::fmod(carrier_ + kTurn * kStep * (0.14f + 0.22f * energy), kTurn);
}

bool DotWave::step(float level, float dt, float width) {
    const bool sound = level >= kSilence;
    if (!presence_.step(sound, kTurn / (sound ? 0.16f : 0.55f), dt) && !sound) return false;
    for (rest_ += std::min(dt, 0.1f); rest_ >= kStep; rest_ -= kStep) tick(loudness(std::max(level, 0.f)));
    light(dt, width);
    return true;
}

// Finds the light of each dot. The columns count from the end of the plate that does not move.
void DotWave::light(float dt, float width) {
    const int     columns = std::min(int(width / kPitch) + 1, kMaxColumns), last = (columns - 1) * kParts;
    const float   half = width / 2, rest = (0.55f + 0.35f * (0.5f + 0.5f * std::sin(clock_ * kTurn / 5.5f))) * (0.4f + 0.6f * live_);
    constexpr float kPart = 1.f / kParts;
    const float   bright_left = std::exp(-dt / 0.15f), dim_left = std::exp(-dt / 0.60f);

    std::array<std::array<std::array<float, kRows>, 2>, kMaxColumns> now{}, all{};
    for (int k = 0; k < 2; ++k) {
        const Beam & b = beams_[k];
        std::array<Point, kMaxColumns * kParts> line;  // The row, and the light.
        for (int i = 0; i <= last; ++i) {
            const float x = float(i) * kPart * kPitch - half, own = std::abs(x), part = x / width + 0.5f;
            // The voice travels from the center to the ends.
            const float ago = own / 150 / kStep, between = ago - std::floor(ago);
            const Point a = b.past[size_t(head_ + 2 * Beam::kPast - 1 - int(ago)) % Beam::kPast], before = b.past[size_t(head_ + 2 * Beam::kPast - 2 - int(ago)) % Beam::kPast];
            const float amplitude = std::lerp(a.x, before.x, between), detail = std::lerp(a.y, before.y, between);
            float       ripples = 0;
            for (auto [phase, ripple] : std::views::zip(b.phase, kRipples)) ripples += ripple[1] * std::sin(kTurn * ripple[0] * part - phase);
            const float ends = smooth(3, 17, half - own), near = 1 - 0.8f * smooth(14, half, own);
            const float braid = (rest + 0.55f * kReach * amplitude * near) * std::sin(kTurn * 1.6f * part - carrier_);
            const float y = kReach * std::tanh((braid + 0.7f * kReach * detail * ripples * near) / kReach) * ends;
            line[size_t(i)] = { k ? y : -y, (0.3f + 0.7f * clamp01(1.8f * amplitude)) * (0.45f + 0.55f * ends) };
        }
        for (int column = 0; column < columns; ++column) {
            // The square of the distance from each dot to the line, and the light of the line there.
            std::array<float, kRows> nearest, light;
            nearest.fill(1e9f);
            light.fill(0);
            for (int i = std::max(column - 3, 0) * kParts; i < std::min((column + 3) * kParts, last); ++i) {
                const Point a = line[size_t(i)];
                const float dy = line[size_t(i) + 1].x - a.x, px = float(column) - float(i) * kPart, scale = 1 / (kPart * kPart + dy * dy);
                // The beam moves faster where it is steep, so it gives less light there.
                const float shine = a.y * (0.45f + 0.55f / std::sqrt(1 + 0.22f * dy * dy * kParts * kParts));
                for (int row = 0; row < kRows; ++row) {
                    const float py = float(row) - kMiddle - a.x, t = std::clamp((px * kPart + py * dy) * scale, 0.f, 1.f);
                    const float ex = px - t * kPart, ey = py - t * dy, d = ex * ex + ey * ey;
                    light[size_t(row)]   = d < nearest[size_t(row)] ? shine : light[size_t(row)];
                    nearest[size_t(row)] = std::min(d, nearest[size_t(row)]);
                }
            }
            for (size_t row = 0; row < kRows; ++row) {
                const float d = nearest[row], core = std::exp(-4 * d);
                Glow &      g = glow_[size_t(k)][size_t(column)][row];
                g.bright = std::max(g.bright * bright_left, core * light[row]);
                g.dim    = std::max(g.dim * dim_left, core * light[row]);
                now[size_t(column)][size_t(k)][row] = std::min(core + 0.5f * std::exp(-1.25f * std::sqrt(d)), 1.2f) * light[row];
                all[size_t(column)][size_t(k)][row] = clamp01(std::max({ now[size_t(column)][size_t(k)][row], g.bright, 0.55f * g.dim }));
            }
        }
    }
    for (int column = 0; column < columns; ++column) {
        for (size_t row = 0; row < kRows; ++row) {
            const auto & [a, b] = all[size_t(column)];
            const auto & [c, d] = now[size_t(column)];
            dots_[size_t(column)][row] = { 1 - (1 - a[row]) * (1 - b[row]), clamp01((c[row] + d[row]) / std::max(a[row] + b[row], 1e-4f)) };
        }
    }
}

void DotWave::draw(ui::Canvas & canvas, ui::Rect plate, const Look & look) const {
    if (!canvas.shows(plate)) return;
    // Core Graphics needs a microsecond for each dot. So the dots go into a picture first, and this is 20 times faster.
    const float           scale = canvas.scale();
    const int             w = int(std::ceil(plate.w * scale)), h = int(std::ceil(plate.h * scale));
    std::vector<uint32_t> pixels(size_t(w) * size_t(h));
    // `edge` is the width of the soft edge in pixels.
    const auto disc = [&](Point at, float radius, float edge, ui::Color c, float alpha) {
        const float reach = radius + edge / 2;
        for (int y = std::max(int(at.y - reach), 0); y < std::min(int(at.y + reach + 1), h); ++y) {
            for (int x = std::max(int(at.x - reach), 0); x < std::min(int(at.x + reach + 1), w); ++x) {
                const float dx = float(x) + 0.5f - at.x, dy = float(y) + 0.5f - at.y, a = 255 * alpha * clamp01((reach - std::sqrt(dx * dx + dy * dy)) / edge);
                uint32_t &  pixel = pixels[size_t(y) * size_t(w) + size_t(x)];
                pixel = std::max(pixel, uint32_t(c.r * a) | uint32_t(c.g * a) << 8 | uint32_t(c.b * a) << 16 | uint32_t(a) << 24);  // The brighter one wins.
            }
        }
    };
    const int   columns = std::min(int(plate.w / kPitch) + 1, kMaxColumns);
    const float half_w = plate.w / 2, half_h = plate.h / 2, open = clamp01(presence_.value);
    for (int column = 0; column < columns; ++column) {
        const auto & screen = dots_[size_t(column)];
        const float  along = float(column) * kPitch, outside = std::max(std::abs(along - half_w) - half_w + half_h, 0.f);
        for (int row = 0; row < kRows; ++row) {
            const float y = (float(row) - kMiddle) * kPitch, mask = smooth(1.4f, 4.6f, half_h - std::sqrt(outside * outside + y * y));  // The plate has round ends.
            const float line = float(row) == kMiddle ? look.alpha : 0;
            // The rows open from the middle row.
            Dot dot{ 0, 1 };
            if (const float from = open > 0 ? kMiddle + (float(row) - kMiddle) / open : -1; from >= 0 && from <= kRows - 1) {
                const auto  low = size_t(from), high = std::min(low + 1, size_t{ kRows - 1 });
                const float part = from - float(low);
                dot = { std::lerp(screen[low].power, screen[high].power, part) * open, std::lerp(screen[low].fresh, screen[high].fresh, part) };
            }
            const float alpha = mask * (line + (0.96f - line) * std::pow(dot.power, 0.9f * (1.4f - 0.4f * dot.fresh)));
            if (alpha <= 0.006f) continue;
            const float radius = kPitch * (0.25f + 0.17f * std::pow(dot.power, 0.6f)) * (1 - 0.18f * (1 - dot.fresh) * smooth(0.03f, 0.2f, dot.power));
            const auto  color = ui::mix(look.line, kPearlCore, std::min(1.15f * dot.power * dot.power, 0.92f) * (0.3f + 0.7f * dot.fresh));
            const Point at{ (look.from_right ? plate.w - along : along) * scale, (half_h + y) * scale };
            // The power makes the numbers mix like light.
            if (dot.power > 0.38f) disc(at, 1.15f * radius * scale, 2.3f * radius * scale, color, std::pow(0.1f * dot.power * dot.power * mask, 0.55f));
            disc(at, radius * scale, 1, color, std::pow(alpha, 0.55f));
        }
    }
    canvas.image({ plate.x, plate.y, float(w) / scale, float(h) / scale }, ui::Image::from_rgba(pixels, w), 0, ui::Fit::pixels);
}

}  // namespace cex
