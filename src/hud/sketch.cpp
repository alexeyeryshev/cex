#include "sketch.hpp"

namespace cex::hud {

Shape & Sketch::add(Shape::Kind kind, Rect r, Ink fill, Ink line) {
    const auto multiplied = [this](Ink c) { return Ink{ c.r * c.a * alpha, c.g * c.a * alpha, c.b * c.a * alpha, c.a * alpha }; };
    return shapes.emplace_back(Shape{ .rect = r, .clip = clip, .fill = multiplied(fill), .line = multiplied(line), .kind = kind, .alpha = alpha });
}
Shape & Sketch::add(Shape::Kind kind, Label label, Rect r, Ink ink) {
    Shape & s = add(kind, r, ink);
    s.label   = int32_t(labels.size());
    labels.push_back(std::move(label));
    return s;
}

void Sketch::pill(Rect r, Ink fill, const Outline & outline, const Shade & shade) {
    add(Shape::Kind::pill, r, fill, outline.ink).a = { outline.width, shade.blur, shade.dy, shade.alpha * alpha };
}
void Sketch::glow(Point center, float rx, float ry, Ink light, float softness) {
    add(Shape::Kind::glow, { center.x - rx, center.y - ry, 2 * rx, 2 * ry }, light).a[0] = softness;
}
void Sketch::gradient(Rect r, Ink top, Ink bottom) { add(Shape::Kind::gradient, r, top, bottom); }
void Sketch::glass(Rect r, Ink fill, const GlassLook & look) {
    Shape & s = add(Shape::Kind::glass, r, fill, look.rim);
    s.a       = { look.width, look.spread, look.glow * alpha, look.prism * alpha };
    s.b[0]    = look.wash * alpha;
}
void Sketch::curve(Point from, Point control, Point to, float half_width, Ink light) {
    add(Shape::Kind::curve, { from.x, from.y, control.x, control.y }, light).a = { to.x, to.y, half_width };
}
void Sketch::rim(Rect r, Rim material, const RimGlow & glow, const ButtonGlow & buttons) {
    Shape & s = add(Shape::Kind::rim, r);
    s.a       = { glow.angle, glow.dock, glow.voice, glow.onset };
    s.b       = { buttons.open, buttons.left, buttons.right, buttons.tilt };
    s.rim     = uint32_t(material);
}
void Sketch::edge(Rect r, float voice) { add(Shape::Kind::edge, r).a[0] = voice; }
void Sketch::island(Rect r, float radius, const IslandGlow & glow) {
    Shape & s = add(Shape::Kind::island, r);
    s.a       = { glow.light.angle, glow.light.dock, glow.light.voice, glow.light.onset };
    s.b       = { radius, glow.red, glow.amber, glow.green };
}
void Sketch::buttons(Rect r, const ButtonGlow & glow) { add(Shape::Kind::buttons, r).b = { glow.open, glow.left, glow.right, glow.tilt }; }

void Sketch::text(Rect box, std::string text, const ui::Font & font, Ink ink, ui::Align align) {
    add(Shape::Kind::text, { std::move(text), font, box.size(), align }, box, ink).a[0] = 2.05f;
}
void Sketch::word(Rect box, std::string text, const ui::Font & font, Ink ink, const Lens & lens) {
    Shape & s = add(Shape::Kind::word, { std::move(text), font, box.size(), ui::Align::center }, box, ink);
    s.a       = { lens.pill.x, lens.pill.center().y, lens.pill.w, lens.wing };
    s.b       = { lens.left, lens.right };
}
void Sketch::symbol(Rect box, std::string name, float size, Ink ink) {
    add(Shape::Kind::text, { std::move(name), { .size = size, .weight = ui::Weight::medium }, box.size(), ui::Align::center, Label::Kind::symbol }, box, ink).a[0] = 1;
}
void Sketch::plate(Rect r, std::string file, float side, Point turn) {
    add(Shape::Kind::plate, { .text = std::move(file), .size = { 256, 256 }, .kind = Label::Kind::file }, r, {}).a = { turn.x, turn.y, side };
}

}  // namespace cex::hud
