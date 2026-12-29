#include "grail.hpp"

#include <numbers>
#include <simd/simd.h>

namespace cex {
using namespace ui;

namespace {

using V = simd_float3;

// The parts of the frame, as distances from the edge of the page to the outside in points.
struct Round {
    float middle, radius;
};
constexpr Round kBar{ 0.8f, 0.8f }, kPearl{ 3.1f, 1.2f }, kRail{ 5.2f, 0.5f };
constexpr float kBand = 6, kStep = 3;                       // The width of the frame, and from one pearl to the next.
constexpr float kStone = 7.5f, kRays = 230;                 // The radius of the hexagon, and half of the width of its light.

float square(float v) { return v * v; }
float unit(float v) { return std::clamp(v, 0.f, 1.f); }
float smooth(float from, float to, float v) { return v = unit((v - from) / (to - from)), v * v * (3 - 2 * v); }
float bell(float v) { return std::exp(-v * v); }

Point stone_of(Rect page) { return { std::round(page.center().x), page.y + 0.5f }; }

// Gold with this much light: brown in the shadow, then orange, yellow, and white in the shine.
V gold(float light) {
    const float r = std::min(light, 1.f), more = std::max(light - 1, 0.f);
    return { r + more, r * (0.23f + 0.47f * r + 0.17f * r * r) + more, r * (0.030f + 0.32f * r * r) + 0.8f * more };
}
// Polished gold. `n` is the direction of the surface: x to the right, y down, z to the user. `lamp` is the way to the light.
V metal(V n, V lamp, bool dark) {
    const float far = simd_length(lamp), near = 1 / (1 + square(far / 260)), hot = 1 / (1 + square(far / 45));
    const float facing = simd_dot(n, simd_normalize(lamp / far + V{ 0, 0, 1 })), corner = simd_dot(n, V{ -0.42f, -0.68f, 0.6f });
    const float room = (dark ? 0.09f : 0.20f) + (dark ? 0.20f : 0.30f) * unit(0.5f - 0.6f * n.y);
    return gold(room + std::exp2(9 * (facing - 1)) * (0.16f + 0.50f * near) + 0.30f * std::exp2(14 * (corner - 1)) + std::exp2(70 * (facing - 1)) * (0.22f + 0.65f * near + 1.2f * hot));
}

// The pearls of one corner, from the last one of the horizontal side to the first one of the vertical side. The origin is the
// middle of the round corner, and the corner is at the top left of it.
std::vector<Point> corner_pearls(float flat_x, float flat_y) {
    const float        r = size::body_radius + kPearl.middle, arc = std::numbers::pi_v<float> / 2 * r, all = flat_x + arc + flat_y;
    const int          n = std::max(int(std::lround(all / kStep)), 1);
    std::vector<Point> out;
    for (int i = 0; i <= n; ++i) {
        const float s = all * float(i) / float(n), angle = std::clamp((s - flat_x) / r, 0.f, std::numbers::pi_v<float> / 2);
        out.push_back({ -r * std::sin(angle) + std::max(flat_x - s, 0.f), -r * std::cos(angle) + std::max(s - flat_x - arc, 0.f) });
    }
    return out;
}

// Makes a picture for a part of the window. `color` gives the light and the coverage of a point.
template <class F> Image paint(Rect r, float scale, const F & color) {
    const int             w = int(std::lround(r.w * scale)), h = int(std::lround(r.h * scale));
    std::vector<uint32_t> out;
    out.reserve(size_t(w) * size_t(h));
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const simd_float4 c = color(r.x + (float(x) + 0.5f) / scale, r.y + (float(y) + 0.5f) / scale);
            const float       a = unit(c.w), grain = 52.9829189f * std::fmod(0.06711056f * float(x) + 0.00583715f * float(y), 1.f);
            const auto        part = [&](float v) { return uint32_t(std::clamp(a * from_light(v / (1 + 0.25f * v)) * 255 + grain - std::floor(grain), 0.f, 255.f)); };
            out.push_back(part(c.x) | part(c.y) << 8 | part(c.z) << 16 | uint32_t(std::clamp(a * 255 + grain - std::floor(grain), 0.f, 255.f)) << 24);
        }
    return Image::from_rgba(out, w);
}

// The light of the hexagon at { kRays, top + 0.5 }. It ends at the line below the title.
Image light(float top, float scale, bool dark) {
    return paint({ 0, 0, 2 * kRays, top + size::header }, scale, [&](float x, float y) -> simd_float4 {
        struct Ray {
            float angle, width, strength;
        };
        static constexpr Ray kAll[] = { { 0.00f, 0.045f, 1.0f }, { 0.27f, 0.030f, 0.7f }, { 0.50f, 0.055f, 1.0f }, { 0.74f, 0.028f, 0.6f }, { 0.95f, 0.050f, 0.9f }, { 1.13f, 0.022f, 0.6f }, { 1.28f, 0.035f, 0.9f }, { 1.42f, 0.018f, 0.7f } };
        const float dx = x - kRays, dy = y - top - 0.5f, far = std::hypot(dx, dy), angle = std::atan2(std::abs(dx), dy);
        float       rays = 0;
        for (const Ray & r : kAll) rays += r.strength * bell((angle - r.angle) / r.width);
        const float glow = 0.62f * bell(far / 11) + 0.30f * std::exp(-far / 20) + 0.10f * std::exp(-far / 70), beams = 0.26f * rays * std::exp(-far / 58) * smooth(3, 18, far);
        const float a    = (glow + beams) * (dy < 0 ? 0.8f : 1 - smooth(size::header * 0.45f, size::header, dy)) * (1 - smooth(kRays * 0.6f, kRays, std::abs(dx)));
        const float hot  = bell(far / 9), warm = std::exp(-far / 30);
        return dark ? simd_float4{ 1, 0.46f + 0.12f * warm + 0.34f * hot, 0.09f + 0.06f * warm + 0.57f * hot, a } : simd_float4{ 1, 0.60f, 0.16f, 0.8f * a };
    });
}

}  // namespace

void Grail::draw(Ui & ui, Rect page) {
    Canvas &    c     = ui.canvas();
    const bool  dark  = ui.theme().dark;
    const Point stone = stone_of(page);
    if (!c.shows(page.inset(-kBand))) return;
    if (const Look now{ page, c.scale(), dark }; look_ != now) {
        if (!light_ || look_.scale != now.scale || look_.dark != now.dark || look_.page.y != page.y) light_ = light(page.y, c.scale(), dark);
        look_ = now;
        parts_.clear();
        const Rect  round = page.inset(size::body_radius);  // Between the middles of the round corners.
        const Point middle{ page.center().x, page.center().y };
        const auto  last  = [](float half) { return half - kStep * std::floor(half / kStep); };  // From the last pearl of a side to its end.
        const auto  pearls = corner_pearls(last(round.w / 2), last(round.h / 2));
        const float pixel = 1 / c.scale();

        const auto frame = [&](float x, float y) -> simd_float4 {
            // The nearest place on the edge of the page, and the direction from there.
            const Point from{ std::clamp(x, round.x, round.right()), std::clamp(y, round.y, round.bottom()) };
            const float dx = x - from.x, dy = y - from.y, length = std::sqrt(dx * dx + dy * dy), d = length - size::body_radius;
            if (length <= 0 || d < -pixel || d > kBand + pixel) return {};
            const V     out{ dx / length, dy / length, 0 }, lamp{ stone.x - x, stone.y - 2 - y, 26 };
            const auto  covered = [&](float outside) { return unit(0.5f - outside / pixel); };
            // The pearls of a side start in its middle.
            Point pearl;
            if (dx == 0) pearl = { middle.x + kStep * std::round((x - middle.x) / kStep) - x, from.y + std::copysign(size::body_radius + kPearl.middle, dy) - y };
            else if (dy == 0) pearl = { from.x + std::copysign(size::body_radius + kPearl.middle, dx) - x, middle.y + kStep * std::round((y - middle.y) / kStep) - y };
            else pearl = { 1e6f, 1e6f };
            float off = square(pearl.x) + square(pearl.y);
            if (std::min({ x - round.x, round.right() - x }) < 2 * kStep && std::min({ y - round.y, round.bottom() - y }) < 2 * kStep) {
                for (const Point & p : pearls) {
                    const Point to{ (dx < 0 || (dx == 0 && x < middle.x) ? round.x + p.x : round.right() - p.x) - x, (dy < 0 || (dy == 0 && y < middle.y) ? round.y + p.y : round.bottom() - p.y) - y };
                    if (const float far = square(to.x) + square(to.y); far < off) pearl = to, off = far;
                }
            }
            off = std::sqrt(off);

            const float near  = 1 / (1 + simd_length_squared(lamp) / square(120));
            V           color = gold(dark ? 0.030f + 0.12f * near : 0.34f + 0.15f * near);
            float       alpha = covered(std::max(-d, d - kBand + 0.3f));
            // One part of the frame over the others. `side` is how far its surface leans to the outside or away from the pearl.
            const auto  over  = [&](float outside, V side) {
                const float part = covered(outside);
                if (part <= 0) return;
                color = simd_mix(color, metal(side + V{ 0, 0, 1 } * std::sqrt(std::max(1 - simd_length_squared(side), 0.f)), lamp, dark), V(part));
                alpha = std::max(alpha, part);
            };
            for (const Round & r : { kRail, kBar }) over(std::abs(d - r.middle) - r.radius, out * std::clamp((d - r.middle) / r.radius, -1.f, 1.f));
            over(off - kPearl.radius, V{ -pearl.x, -pearl.y, 0 } * (std::min(off / kPearl.radius, 1.f) / std::max(off, 1e-6f)));
            return simd_make_float4(color, alpha);
        };
        const float corner = std::ceil(kBand + pixel) + size::body_radius, band = std::ceil(kBand + pixel) + 1;
        const Rect  all    = page.inset(corner - size::body_radius < 0 ? 0 : -(corner - size::body_radius));
        for (const float x : { all.x, all.right() - corner })
            for (const float y : { all.y, all.bottom() - corner }) parts_.push_back({ { x, y, corner, corner }, {} });
        for (const float y : { all.y, all.bottom() - band }) parts_.push_back({ { all.x + corner, y, all.w - 2 * corner, band }, {} });
        for (const float x : { all.x, all.right() - band }) parts_.push_back({ { x, all.y + corner, band, all.h - 2 * corner }, {} });
        for (Part & p : parts_) p.picture = paint(p.at, c.scale(), frame);
    }
    for (const Part & p : parts_) c.image(p.at, p.picture, 0, Fit::stretch);
    c.image({ stone.x - kRays, 0, 2 * kRays, page.y + size::header }, light_, 0, Fit::stretch);

    const auto hexagon = [&](float radius) {
        Path p;
        for (int i = 0; i < 6; ++i) {
            const float a = std::numbers::pi_v<float> / 3 * float(i);
            const Point at{ stone.x + radius * std::sin(a), stone.y - radius * std::cos(a) };
            i ? p.line(at) : p.move(at);
        }
        return p.close();
    };
    c.fill(hexagon(kStone), dark ? Gradient{ rgb(0xfff0c0), rgb(0xb97a1f) } : Gradient{ rgb(0xe6b64f), rgb(0x8f5c10) });
    c.fill(hexagon(kStone - 1.4f), dark ? Gradient{ rgb(0xffffff), rgb(0xffefc2) } : Gradient{ rgb(0xffffff), rgb(0xfff3d0) });
    c.stroke(hexagon(kStone - 4), rgb(dark ? 0xd9982f : 0xb67a1a), { .width = 1.1f });
}

}  // namespace cex
