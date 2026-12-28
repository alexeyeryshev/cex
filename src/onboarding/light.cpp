#include "light.hpp"

#include "../base/log.hpp"

namespace cex::guide {
namespace {

constexpr float kAdds = .03f;  // Light on a dark page has nearly no alpha, so it adds to the light behind it.

}  // namespace

void Glow::light_up(Ink & s, Point p) const {
    const float d = (square(p.x - at.x) + square((p.y - at.y) / flat)) / square(radius), k = .5f / square(softness), end = std::exp(-k);
    if (d >= 1) return;
    const float a = ink.a * (std::exp(-k * d) - end) / (1 - end) * (1 - d);  // As in `resources/hud.metal`.
    s = { std::lerp(s.r, ink.r, a), std::lerp(s.g, ink.g, a), std::lerp(s.b, ink.b, a), s.a };
}

std::array<Glow, 2> burst(const Look & look, Color surface, Point at, const Ink & light, float k, float reach) {
    const float peak   = std::max({ light.r, light.g, light.b });
    const auto  change = [&](float l, float s, float fall) {
        return look.dark ? light_of(std::min(s * (1 + l * k * fall), 1.f)) - light_of(s) : std::pow(1 - .2f * (1 - l / peak) * (1 - std::exp(-.45f * peak * k * fall)), 2.2f) - 1;
    };
    Ink wide, narrow;
    for (const auto & [c, s] : { std::pair{ &Ink::r, surface.r }, { &Ink::g, surface.g }, { &Ink::b, surface.b } }) {
        const float all = change(light.*c, s, 1), far = change(light.*c, s, .1923f) / .4145f;
        wide.*c   = look.dark ? std::min(far, all) : std::max(far, all);
        narrow.*c = all - wide.*c;
    }
    // Paint on a light page has a stronger color than the change that it makes.
    const auto ink = [&](const Ink & d) {
        const float a = look.dark ? kAdds : -std::min({ d.r, d.g, d.b }), on = look.dark ? 0 : 1;
        return a > 1e-4f ? Ink{ on + d.r / a, on + d.g / a, on + d.b / a, a } : Ink{};
    };
    return { Glow{ at, 2.2f * reach, .3f, ink(wide) }, Glow{ at, .8f * reach, .38f, ink(narrow) } };
}

void lit_fill(Pen & p, Rect r, Color surface, float radius, std::span<const Glow> glows) {
    if (!p.ui.drawing()) return;
    if (std::ranges::none_of(glows, [](const Glow & g) { return g.ink.a > 0; })) return p.fill(r, surface, radius);
    // Small tiles of one color each are much faster than a gradient, and the steps are too small to see.
    constexpr float kTile = 8;
    const auto      cut   = p.ui.canvas().clip(r, radius);
    const auto      color_at = [&](float x, float y) {
        Ink lit = hud::ink(surface);
        for (const Glow & g : glows) g.light_up(lit, { x + kTile / 2, y + kTile / 2 });
        const auto byte = [](float light) { return static_cast<uint32_t>(std::lround(255 * value_of(light))); };
        return byte(lit.r) << 16 | byte(lit.g) << 8 | byte(lit.b);
    };
    for (float y = r.y; y < r.bottom(); y += kTile) {
        uint32_t color = color_at(r.x, y);
        for (float x = r.x, start = x; x < r.right();) {
            x += kTile;
            const uint32_t next = x < r.right() ? color_at(x, y) : ~0u;
            if (next == color) continue;
            p.fill(p.snapped({ start, y, std::min(x, r.right()) - start, std::min(kTile, r.bottom() - y) }), ui::rgb(color, surface.a));
            start = x, color = next;
        }
    }
}
void lit_sheet(Pen & p, Rect r, float radius, std::span<const Glow> glows) {
    p.lift(r, radius, Lift::floating, p.c.page);
    lit_fill(p, r, p.sheet(), radius, glows);
    p.border(r, radius, p.c.line, .5f);
}

Ink Lights::ink(const Ink & light, float k) const {
    const float peak = std::max({ light.r, light.g, light.b });
    if (peak * k < 1e-4f) return {};
    if (look_.dark) return { light.r * k / kAdds, light.g * k / kAdds, light.b * k / kAdds, kAdds };
    const auto deep = [&](float v) { return .85f * std::pow(v / peak, paint_.depth); };
    return { deep(light.r), deep(light.g), deep(light.b), clamp01(paint_.gain * peak * k) };
}

void Lights::line(Point from, Point to, float half_width, const Ink & light, float k, float tail) {
    const Point way   = to - from;
    const int   parts = tail < 1 ? std::clamp(static_cast<int>(std::hypot(way.x, way.y) / 2), 1, 5) : 1;
    for (int i = 0; i < parts; ++i) {
        const auto  at   = [&](float t) { return Point{ from.x + way.x * t, from.y + way.y * t }; };
        const float step = 1.f / static_cast<float>(parts), start = static_cast<float>(i) * step, part = std::lerp(std::sqrt(tail), 1.f, start + step / 2);
        if (const Ink c = ink(light, k * part); c.a > 0) lines_.push_back({ at(start), at(start + step), half_width * part, c });
    }
}

Layer Lights::start(const Pen & p, Painter & painter) const {
    if (!p.ui.drawing() || (glows_.empty() && lines_.empty())) return {};
    // The picture covers only the part of the page that has lights.
    Point      from{ 1e6f, 1e6f }, to{ -1e6f, -1e6f };
    const auto cover = [&](Point at, float r) { from = { std::min(from.x, at.x - r), std::min(from.y, at.y - r) }, to = { std::max(to.x, at.x + r), std::max(to.y, at.y + r) }; };
    for (const Glow & g : glows_) cover(g.at, g.radius);
    for (const Line & l : lines_) cover(l.from, l.half_width), cover(l.to, l.half_width);
    const Rect page = p.ui.canvas().area();
    from = { std::max(std::floor(from.x) - 1, page.x), std::max(std::floor(from.y) - 1, page.y) }, to = { std::min(std::ceil(to.x) + 1, page.right()), std::min(std::ceil(to.y) + 1, page.bottom()) };
    const Rect r{ from.x, from.y, to.x - from.x, to.y - from.y };
    if (r.w <= 0 || r.h <= 0) return {};

    hud::Sketch s = Painter::sketch(look_, r.size());
    for (const Glow & g : glows_) g.softness > 0 ? s.glow(g.at - from, g.radius, g.radius, g.ink, g.softness) : s.disc(g.at - from, g.radius, g.ink);
    for (const Line & l : lines_) s.curve(l.from - from, { (l.from.x + l.to.x) / 2 - from.x, (l.from.y + l.to.y) / 2 - from.y }, l.to - from, l.half_width, l.ink);
    return painter.start(p, r, std::move(s));
}

hud::Sketch Painter::sketch(const Look & look, Size size) {
    hud::Sketch s;
    if (!look.dark) s.gradient({ 0, 0, size.w, size.h }, { 1, 1, 1, 1 }, { 1, 1, 1, 1 });
    return s;
}
Layer Painter::start(const Pen & p, Rect r, hud::Sketch s, bool light) {
    Layer layer;
    if (!std::exchange(used_, true)) {
        queue_.run([this] {
            if (auto made = hud::Renderer::make()) renderer_ = std::move(*made), ready_ = true;
            else log("the guide has no lights: {}", made.error().message);
        });
    }
    if (!ready_) return layer;
    std::promise<ui::Image> picture;
    layer.at_ = { r.x, r.y }, layer.light_ = light || !p.c.dark, layer.picture_ = picture.get_future();
    queue_.run([this, s = std::move(s), size = r.size(), scale = p.ui.canvas().scale() * p.scale(), picture = std::move(picture)] mutable { picture.set_value(renderer_->picture(s, size, scale)); });
    return layer;
}

}  // namespace cex::guide
