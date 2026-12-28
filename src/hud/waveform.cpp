#include "waveform.hpp"

#include "curves.hpp"

namespace cex::hud {
namespace {

struct Colors {
    Ink base, core, glow;
};
Colors colors_of(Scope look, const Oscilloscope::State & s) {
    const auto pick = [&](Ink pearl, Ink ember, Ink work, Ink error) { return mix(mix(look == Scope::hex_ember ? ember : pearl, work, s.work), error, s.error); };
    return { pick(kPearl, ink(0xee945a), ink(0xb2c7e6), ink(0xff614f)), pick(kPearlCore, ink(0xfff4e6), ink(0xebf2ff), kCoralCore),
             pick(kPearl, ink(0xf28e52, 0.55f), ink(0x94b8ee, 0.45f), ink(0xff5e4e, 0.52f)) };
}

// The beams in one place of the picture.
struct Screen {
    const Oscilloscope & scope;
    Point                center;
    float                sx, sy;
    float size() const { return std::min(sx, sy); }
};

// --- Dots --------------------------------------------------------------------------------------------------------

void draw_dots(Sketch & s, const Screen & at, Scope look, const Colors & c, const Pose & pose) {
    const auto & state = at.scope.state();
    const bool   ghost = look == Scope::ghost_matrix, ember = look == Scope::hex_ember;
    const float  half_w = state.width / 2, half_h = at.scope.height / 2, presence = 0.5f + 0.5f * std::max(state.live, state.work);
    // The dots fade to the edge of the pill, and earlier to its ends.
    const float edge = ghost ? 5.4f : ember ? 4.6f : 3.8f, end_from = ghost ? 0.68f : ember ? 0.74f : 0.80f, end_to = ghost ? 0.97f : ember ? 0.98f : 0.99f;
    const Rect  before = std::exchange(s.clip, { at.center.x - half_w * at.sx, at.center.y - half_h * at.sy, state.width * at.sx, at.scope.height * at.sy });

    for (int column = 0; column < Oscilloscope::kColumns; ++column) {
        const float x = float(column - Oscilloscope::kColumns / 2) * Oscilloscope::kPitch, nx = x / half_w, side = std::abs(nx);
        for (int row = 0; row < Oscilloscope::kRows; ++row) {
            const float y = float(row - Oscilloscope::kRows / 2) * Oscilloscope::kPitch, ny = y / half_h;
            const float depth = half_h - std::hypot(std::max(std::abs(x) - half_w + half_h, 0.f), y);
            const float mask  = smooth(0.9f, edge, depth) * (1 - smooth(end_from, end_to, side));
            if (mask <= 0.005f) continue;

            auto [power, fresh] = at.scope.dots()[size_t(column)][size_t(row)];
            if (ghost) power = smooth(0.20f, 0.88f, power);
            if (pose.reveal < 1.95f) {
                const float open = 1 - smooth(pose.reveal - 0.14f, pose.reveal + 0.06f, side), crest = open * smooth(pose.reveal - 0.22f, pose.reveal - 0.04f, side);
                if (open <= 0.01f) continue;
                power = clamp01(power * open + 0.45f * crest), fresh = std::max(fresh, 0.85f * crest);
            }
            if (pose.scan_alpha > 0.01f) {
                const float band = pose.scan_alpha * std::exp(-(nx - pose.scan) * (nx - pose.scan) / 0.042f);
                power = clamp01(power + 0.62f * band), fresh = std::max(fresh, 0.90f * band);
            }
            if (pose.ripple_alpha > 0.01f) {
                const float off = std::hypot(nx, 0.42f * ny) - pose.ripple, ring = pose.ripple_alpha * std::exp(-off * off / 0.022f);
                power = clamp01(power + 0.68f * ring), fresh = std::max(fresh, 0.92f * ring);
            }

            const float dark  = presence * (!ghost ? 0.068f * (1 - 0.76f * smooth(0.28f, 0.90f, std::abs(ny))) : row == Oscilloscope::kRows / 2 ? 0.20f * (1 - smooth(0.22f, 0.82f, side)) : 0);
            const float alpha = mask * (dark + (0.96f - dark) * std::pow(power, (ghost ? 0.78f : 0.92f) * (1.4f - 0.4f * fresh)));
            if (alpha <= 0.008f) continue;
            const float radius = at.size() * Oscilloscope::kPitch * (0.24f + 0.17f * std::pow(power, 0.6f)) * (1 + 0.18f * (fresh - 1) * smooth(0.03f, 0.20f, power));
            const Ink   color  = mix(c.base, c.core, std::min(1.15f * power * power, 0.92f) * (0.30f + 0.70f * fresh));
            const Point dot{ at.center.x + x * at.sx, at.center.y + y * at.sy };
            if (const float halo = (ember ? 0.16f : 0.11f) * power * power * mask; power > 0.36f && halo > 0.012f) s.glow(dot, 2.4f * radius, 2.4f * radius, fade(color, halo), 0.45f);
            s.disc(dot, radius, fade(color, alpha));
        }
    }
    s.clip = before;
}

// --- Lines -------------------------------------------------------------------------------------------------------

struct Ribbon {
    int   beam = 0;
    float amplitude = 1, taper = 1.3f, feather = 14;  // `taper` fades the ends, and `feather` is their part without a wave.
    float span(float width) const { return std::max(width - 10, 12.f); }
    float end(float x, float width) const { return 1 - smooth(0.55f, 1, 2 * std::abs(x) / span(width)); }
    // The place in the picture and the light.
    std::pair<Point, float> at(const Screen & to, float x) const {
        const auto [y, light] = to.scope.beam(beam, x, feather);
        return { { to.center.x + x * to.size(), to.center.y + y * Oscilloscope::kPitch * 0.86f * amplitude * to.size() }, light };
    }
};

void draw_glow(Sketch & s, const Screen & to, const Ribbon & r, Ink color, float radius, float strength) {
    constexpr int kSpots = 24;
    const float   width = to.scope.state().width, span = r.span(width);
    for (int i = 0; i < kSpots; ++i) {
        const float x = span * (float(i) / (kSpots - 1) - 0.5f), end = r.end(x, width);
        const auto [p, light] = r.at(to, x);
        const float alpha = strength * (0.40f + 0.60f * clamp01(1.45f * light)) * std::pow(end, r.taper), size = radius * (0.55f + 0.45f * end) * to.size();
        if (alpha > 0.004f) s.glow(p, 1.45f * size, size, fade(color, alpha), 0.42f);
    }
}
void draw_line(Sketch & s, const Screen & to, const Ribbon & r, Ink color, float half_width, float strength) {
    constexpr int kParts = 36;
    const float   width = to.scope.state().width, step = r.span(width) / kParts;
    const auto    middle = [](Point a, Point b) { return Point{ (a.x + b.x) / 2, (a.y + b.y) / 2 }; };
    // Each part goes from the middle of one step to the middle of the next step, so the line has no corners.
    for (int i = 1; i < kParts; ++i) {
        const float x = float(i - kParts / 2) * step, end = r.end(x, width);
        const auto [p, light] = r.at(to, x);
        if (const float alpha = strength * (0.42f + 0.58f * clamp01(1.45f * light)) * std::pow(end, r.taper); alpha > 0.005f)
            s.curve(middle(r.at(to, x - step).first, p), p, middle(p, r.at(to, x + step).first), half_width * (0.35f + 0.65f * end) * to.size(), fade(color, alpha));
    }
}

void draw_braid(Sketch & s, const Screen & to, const Colors & c) {
    const auto &     state = to.scope.state();
    const Ink        back  = mix(mix(ink(0xc4baa8, 0.72f), ink(0xb2c7e6), state.work), ink(0xff614f), state.error);
    constexpr Ribbon kFront, kBack{ .beam = 1, .amplitude = 0.92f, .taper = 1.4f };
    draw_glow(s, to, kBack, c.glow, 5.2f, 0.09f);
    draw_glow(s, to, kFront, c.glow, 6.0f, 0.14f);
    draw_line(s, to, kBack, back, 0.62f, 0.62f);
    draw_line(s, to, kFront, c.core, 0.78f, 0.98f);
}
void draw_horizon(Sketch & s, const Screen & to, const Colors & c) {
    constexpr int   kParts = 16;
    constexpr Ribbon kLine{ .amplitude = 1.06f, .taper = 1.6f, .feather = 15 };
    const float     half = std::max(to.scope.state().width / 2 - 12, 6.f) * to.size(), step = 2 * half / kParts, y = to.center.y;
    for (int i = 0; i < kParts; ++i) {
        const float x = step * float(i) - half, alpha = 0.24f * (1 - smooth(0.15f, 1, std::abs(x + step / 2) / half));
        if (alpha > 0.008f) s.curve({ to.center.x + x, y }, { to.center.x + x + step / 2, y }, { to.center.x + x + step, y }, 0.28f * to.size(), fade(kPearl, 0.22f * alpha));
    }
    draw_glow(s, to, kLine, c.glow, 7.2f, 0.16f);
    draw_glow(s, to, kLine, c.base, 3.2f, 0.18f);
    draw_line(s, to, kLine, c.core, 0.68f, 0.99f);
}

// --- The plate and its lights ------------------------------------------------------------------------------------

void draw_plate(Sketch & s, Rect r, const Oscilloscope::State & state, const Pose & pose, float sx, float sy) {
    const float flash = clamp01(pose.flash), prism = clamp01(pose.prism);
    const Ink   rim   = mix(mix(ink(0xf2f7ff, 0.16f), ink(0xf6f2e8, 0.24f), clamp01(0.85f * (state.energy + flash))), ink(0xff7060, 0.42f), state.error);
    s.pill(r, {}, {}, { 7.5f * sx, 2 * sy, 0.34f * clamp01(sy) });
    s.glass(r, kSmoke, { .rim = rim, .width = (0.55f + 0.42f * flash + 0.22f * prism) * std::max(std::min(sx, sy), 0.5f), .spread = (4.5f + 3.2f * flash) * sx,
                         .glow = 0.03f + 0.025f * state.energy + 0.24f * flash + 0.08f * prism, .prism = 0.06f + 0.12f * flash + 0.42f * prism, .wash = 0.015f + 0.04f * flash });
}

// The point at a part of the way around the pill, clockwise from the left end of its top line.
Point on_rim(float part, Rect r) {
    const float height = std::min(r.w, r.h), radius = std::max(height / 2 - 0.8f, 1.f), straight = r.w - height, arc = kPi * radius;
    const Point c = r.center();
    float       way = wrap(part, 1) * 2 * (straight + arc);
    const float side = way < straight + arc ? 1.f : -1.f;  // First the top line and the right end, then the same turned around.
    if (side < 0) way -= straight + arc;
    if (way < straight) return { c.x + side * (way - straight / 2), c.y - side * radius };
    const float angle = (way - straight) / radius - kPi / 2;
    return { c.x + side * (straight / 2 + radius * std::cos(angle)), c.y + side * radius * std::sin(angle) };
}
void draw_comet(Sketch & s, Rect r, const Pose & pose, const Colors & c, float size) {
    if (pose.comet_alpha <= 0.01f || r.h < 6) return;
    for (int i = 0; i < 10; ++i) {
        const float k = float(i) / 9, radius = (4 - 1.9f * k) * size;
        s.glow(on_rim(pose.comet - 0.085f * k, r), radius, radius, fade(c.glow, 0.42f * pose.comet_alpha * (1 - k) * (1 - 0.45f * k)), 0.44f);
    }
    s.disc(on_rim(pose.comet, r), 1.05f * size, fade(c.core, 0.92f * pose.comet_alpha));
}
void draw_glints(Sketch & s, Rect r, const Pose & pose, const Colors & c, float size) {
    if (pose.glints_alpha <= 0.01f || r.h <= 6) return;
    for (const float side : { -1.f, 1.f }) {
        const Point p{ r.center().x + side * pose.glints * std::max(r.w / 2 - 0.36f * r.h, 2.f), r.center().y };
        s.glow(p, 5.5f * size, 4.675f * size, fade(c.glow, 0.55f * pose.glints_alpha), 0.45f);
        s.disc(p, 1.25f * size, fade(c.core, 0.85f * pose.glints_alpha));
    }
}
void draw_filament(Sketch & s, Rect r, const Pose & pose, const Colors & c, float size) {
    const float light = std::max(pose.filament, 1 - smooth(0.07f, 0.38f, pose.sy));  // A flat pill is only a line.
    if (light <= 0.01f) return;
    const Rect line = r.centered({ std::max(0.78f * r.w, 2.f), std::max(1.35f * size, 0.07f * r.h) });
    s.glow(r.center(), 0.55f * line.w, 3 * line.h, fade(c.glow, 0.45f * light), 0.45f);
    s.pill(line, fade(c.core, 0.88f * light));
}

}  // namespace

void draw_waveform(Sketch & s, const Oscilloscope & scope, const Pose & pose, Point center, const WaveformLook & look) {
    const auto & state = scope.state();
    const Colors c     = colors_of(look.scope, state);
    const float  sx = look.size * pose.sx, sy = look.size * pose.sy, before = s.alpha;
    const Rect   r = Rect{ center.x, center.y, 0, 0 }.centered({ (state.width + look.extra) * sx, scope.height * sy });

    if (pose.alpha > 0.004f) {
        s.alpha = before * pose.alpha;
        if (!look.on_glass) draw_plate(s, r, state, pose, sx, sy);
        if (const float level = std::max(state.glow, 0.85f * state.error); level > 0.02f && r.h > 4) {
            const Rect clip = std::exchange(s.clip, r);
            s.glow(center, (30 + 20 * level) * sx, 0.48f * r.h, fade(c.glow, (0.11f + 0.07f * state.error) * clamp01(level)), 0.52f);
            s.clip = clip;
        }
        draw_comet(s, r, pose, c, look.size);
        draw_glints(s, r, pose, c, look.size);
        draw_filament(s, r, pose, c, look.size);
    }
    if (pose.afterglow > 0.004f) {
        const float a = clamp01(pose.afterglow), radius = (6 + 4.5f * a) * look.size;
        s.alpha = before;
        s.glow(center, radius, radius, fade(c.glow, 0.52f * a), 0.42f);
        s.disc(center, 1.1f * (1 + a) * look.size, fade(c.core, 0.96f * a));
        s.alpha = before * pose.alpha;
    }
    if (pose.alpha > 0.004f) {
        const Screen screen{ scope, center, sx, sy };
        if (look.scope == Scope::silk_braid) draw_braid(s, screen, c);
        else if (look.scope == Scope::horizon_line) draw_horizon(s, screen, c);
        else if (sy >= 0.12f) draw_dots(s, screen, look.scope, c, pose);
    }
    s.alpha = before;
}

}  // namespace cex::hud
