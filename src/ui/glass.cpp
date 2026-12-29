#include "glass.hpp"

#include <CoreGraphics/CoreGraphics.h>
#include <numbers>

namespace cex::ui::glass {
namespace {

Color fill_color(bool dark, Fill kind, float hover, float press, float on) {
    if (kind == Fill::stop) return press > 0 ? mix(kRed, rgb(0xc4261e), press) : mix(kRed, rgb(0xff6a60), 0.55f * hover);
    if (kind == Fill::solid) return ink(dark, dark ? 0.92f + 0.08f * hover - 0.16f * press : 0.88f + 0.12f * hover - 0.14f * press);
    if (kind == Fill::primary) return rgb(0xf8f7f5, 0.95f + 0.05f * hover - 0.14f * press);
    if (kind == Fill::chip) return gray(255, 0.085f + 0.06f * hover + 0.03f * press);
    const float a = (kind == Fill::soft ? 0.12f : 0.f) + 0.18f * on + (1 - 0.6f * on) * (hover * (kind == Fill::soft ? 0.06f : 0.10f) + press * 0.06f);
    return ink(dark, dark ? a : a * 0.62f);
}
void draw_fill(Canvas & c, Rect r, float radius, bool dark, Fill kind, float hover, float press, float on) {
    if (kind == Fill::crimson) {
        c.fill(r, Gradient{ mix(rgb(0xb8332e), rgb(0xda443d), hover), mix(rgb(0x8c1c1c), rgb(0xae2826), hover) }, radius);
        c.fill(r, gray(0, 0.22f * press), radius);
        return c.border(r, { rgb(0xffb4aa, 0.34f), 0.5f }, radius);
    }
    c.fill(r, fill_color(dark, kind, hover, press, on), radius);
    if (kind != Fill::chip) return;
    c.border(r, { gray(255, 0.07f), 0.5f }, radius);
    c.fill(r, rgb(0xf4f2ef, (0.92f - 0.08f * press) * on), radius);
}
Color ink_color(bool dark, Fill kind, float hover, float on, bool low) {
    if (kind == Fill::stop || kind == Fill::crimson) return kWhite;
    if (kind == Fill::solid || kind == Fill::primary) return dark ? fade(kNight, 0.95f) : kWhite;
    const float rest = low ? kInk2 : 0.88f;
    if (kind == Fill::chip) return mix(gray(255, std::lerp(rest, kInk + 0.03f, hover)), fade(kNight, 0.95f), on);
    return ink(dark, std::lerp(rest, kInk + 0.03f, std::max(hover, on)));
}

}  // namespace

Control control(Ui & ui, Rect r, std::string_view label, const ControlOptions & o, Here here) {
    const auto  a     = ui.area(r.inset(-1));
    const Touch t     = ui.touch(o.reach.value_or(r), { .label = label, .value = o.on ? "1" : "", .tooltip = o.tooltip, .cursor = Cursor::hand, .enabled = o.enabled }, here);
    const float hover = ui.animate(t.hover, t.hover ? 52 : 26, here), press = ui.animate(t.press, t.press ? 57 : 18, here), on = ui.animate(o.on, 30, here);
    const Rect  in    = r.inset(r.w * 0.03f * press, r.h * 0.03f * press);
    if (!o.bare) draw_fill(ui.canvas(), in, o.radius < 0 ? in.h / 2 : o.radius, o.dark, o.fill, hover, press, on);
    return { t.clicked, o.enabled ? ink_color(o.dark, o.fill, hover, on, o.low) : ink(o.dark, kInk3), in, t };
}
bool icon(Ui & ui, Rect r, std::string_view symbol, std::string_view label, const ControlOptions & o, float size, Weight weight, Here here) {
    ControlOptions with_tip = o;
    if (o.tooltip.empty()) with_tip.tooltip = label;
    const Control c = control(ui, r, label, with_tip, here);
    glass::symbol(ui.canvas(), c.rect, symbol, size, c.ink, weight);
    return c.clicked;
}
bool puck(Ui & ui, Point p, float side, std::string_view symbol, std::string_view label, float size, bool danger, float reach, Here here) {
    const Rect  r{ p.x - side / 2, p.y - side / 2, side, side };
    const auto  a     = ui.area(r.inset(-1));
    const Touch t     = ui.touch(r.inset(-reach), { .label = label, .tooltip = label, .cursor = Cursor::hand }, here);
    const float hover = ui.animate(t.hover, t.hover ? 52 : 26, here), press = ui.animate(t.press, t.press ? 57 : 18, here), hot = std::max(hover * 0.72f, press);
    const Rect  in    = r.inset(side * 0.03f * press);
    const Color rest  = fade(kSmoke, 0.52f);
    ui.canvas().box(in, danger ? mix(rest, press > 0 ? rgb(0xc4261e) : kRed, hot > 0 ? 1.f : 0.f) : mix(rest, gray(255, 0.36f), hot), { gray(255, 0.20f), 0.5f }, side / 2);
    glass::symbol(ui.canvas(), in, symbol, size, kWhite, size < 12 ? Weight::semibold : Weight::medium);
    return t.clicked;
}
void green_switch(Ui & ui, Rect r, bool on, bool dark, Here here) {
    const auto  a = ui.area(r.inset(-3));
    const float t = std::clamp(ui.animate(on, 30, here), 0.f, 1.f), side = r.h - 4;
    ui.canvas().fill(r, mix(dark ? gray(255, 0.20f) : gray(0, 0.14f), dark ? kGreen : rgb(0x34c759), t), r.h / 2);
    ui.canvas().box({ r.x + 2 + (r.w - 4 - side) * t, r.y + 2, side, side }, kWhite, { kClear, 0 }, side / 2, { gray(0, 0.34f), 2.5f, 0.5f });
}
bool slider(Ui & ui, Rect r, float & value, float min, float max, std::string_view label, float knob, bool dark, Here here) {
    const Touch t      = ui.touch(r, { .label = label, .value = std::format("{:g}", value), .role = "slider", .cursor = Cursor::hand }, here);
    const float before = value;
    if (ui.handling() && t.press) value = min + (max - min) * std::clamp((ui.pointer().x - r.x - knob / 2) / std::max(r.w - knob, 1.f), 0.f, 1.f);
    const float x = r.x + knob / 2 + (r.w - knob) * std::clamp((value - min) / (max - min), 0.f, 1.f), y = r.center().y;
    ui.canvas().fill({ r.x, y - 2, r.w, 4 }, ink(dark, 0.18f), 2);
    ui.canvas().fill({ r.x, y - 2, x - r.x, 4 }, ink(dark, 0.88f), 2);
    ui.canvas().box({ x - knob / 2, y - knob / 2, knob, knob }, kWhite, { kClear, 0 }, knob / 2, { gray(0, 0.36f), 3, 0.5f });
    return value != before;
}

void symbol(Canvas & c, Rect box, std::string_view name, float size, Color color, Weight weight) { c.symbol(box, name, size, color, weight, true); }
void tick(Canvas & c, Point p, float size, float part, Color color) {
    if (part <= 0) return;
    const float half = 0.6f * size;
    const auto  written = c.clip(Rect{ p.x - half, p.y - size, 2 * half * std::min(part, 1.f), 2 * size });
    symbol(c, p, "checkmark", size, color, Weight::semibold);
}
void badge(Canvas & c, Point p, float part, bool still) {
    const float r = still ? 10 : 10 * (0.62f + 0.38f * part);
    c.fill({ p.x - r, p.y - r, 2 * r, 2 * r }, fade(kGreen, 0.20f), r);
    tick(c, p, 10.5f, (part - 0.18f) / 0.82f, kTick);
}
void ring(Canvas & c, Point p, float r, float width, float left, float ink, float track) {
    constexpr float kTurn = 2 * std::numbers::pi_v<float>;
    c.stroke(Path().ellipse({ p.x - r, p.y - r, 2 * r, 2 * r }), gray(255, track), { .width = width });
    if (left > 0.004f) c.stroke(Path().arc(p, r, (0.75f - std::min(left, 1.f)) * kTurn, 0.75f * kTurn), gray(255, ink), { .width = width });
}
void tail(Canvas & c, Rect box, std::string_view text, const Font & font, Color color) {
    const float w = text_width(text, font);
    if (w <= box.w + 0.5f || !c.cg()) return c.text({ box.x, box.y, std::max(box.w, w + 1), box.h }, text, font, color);
    const auto in    = c.clip(box);
    const auto layer = c.alpha(1);
    c.text({ box.x, box.y, w + 1, box.h }, text, font, color);
    CGContextSetBlendMode(c.cg(), kCGBlendModeDestinationOut);
    c.fill({ box.right() - 30, box.y, 30, box.h }, Gradient{ kClear, kBlack, true });
}
void handle(Canvas & c, Point p, float side) { c.box({ p.x - side / 2, p.y - side / 2, side, side }, kWhite, { gray(0, 0.38f), 0.5f }, side / 2, { gray(0, 0.46f), 3.5f, 0 }); }
void plate(Canvas & c, Rect r, float radius) {
    if (!c.shows(r.inset(-9))) return;
    {
        const auto shadow = c.shadow({ gray(0, 0.38f), 9 });
        c.fill(r, rgb(0x17171b, 0.86f), radius);
    }
    c.border(r, { gray(255, 0.18f), 1 / c.scale() }, radius);
}
void sheet(Canvas & c, Rect r, float radius, bool dark) { c.box(r, dark ? rgb(0x2b2b2f) : kWhite, { ink(dark, dark ? 0.16f : 0.12f), 0.5f }, radius, { gray(0, dark ? 0.44f : 0.20f), 22, 0 }); }
void seam(Canvas & c, float x, float mid, float height, Color color) { c.fill({ x, mid - height / 2, 0.5f, height }, color); }

}  // namespace cex::ui::glass
