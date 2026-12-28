#include "glyphs.hpp"

#include <numbers>

#include "../base/text.hpp"

namespace cex {
namespace {

using ui::Path, ui::Point, ui::Rect;

// Draws on a grid of 16 units.
struct Pen {
    ui::Canvas & canvas;
    Rect         box;
    ui::Color    ink;
    float        width = 1.3f;

    [[nodiscard]] float unit() const { return box.w / 16; }
    [[nodiscard]] Rect  at(Rect r) const { return { box.x + r.x * unit(), box.y + r.y * unit(), r.w * unit(), r.h * unit() }; }
    [[nodiscard]] Path  path(std::initializer_list<Point> points) const {
        Path out;
        for (bool first = true; const Point p : points) {
            const Point to{ box.x + p.x * unit(), box.y + p.y * unit() };
            std::exchange(first, false) ? out.move(to) : out.line(to);
        }
        return out;
    }
    void line(std::initializer_list<Point> points) const { stroke(path(points)); }
    void stroke(const Path & p) const { canvas.stroke(p, ink, { .width = width * unit() }); }
    void frame(Rect r, float radius) const { stroke(Path().rect(at(r), radius * unit())); }
    void fill(Rect r, float radius) const { canvas.fill(at(r), ink, radius * unit()); }
    void disc(Point c, float radius) const { fill({ c.x - radius, c.y - radius, 2 * radius, 2 * radius }, radius); }
    // The line makes the corners round.
    void shape(std::initializer_list<Point> points) const {
        const Path p = path(points).close();
        canvas.fill(p, ink);
        stroke(p);
    }
};

}  // namespace

void draw_glyph(ui::Canvas & canvas, Rect box, Glyph glyph, ui::Color ink, bool bold) {
    if (!canvas.shows(box)) return;
    const Pen pen{ canvas, box, ink, bold ? 1.45f : 1.3f };
    switch (glyph) {
        case Glyph::stop: return pen.fill({ 3.2f, 3.2f, 9.6f, 9.6f }, 1.8f);
        case Glyph::pause: return pen.fill({ 4.1f, 3, 2.8f, 10 }, 1), pen.fill({ 9.1f, 3, 2.8f, 10 }, 1);
        case Glyph::play: return Pen{ canvas, box, ink, 0.9f }.shape({ { 4.6f, 3.4f }, { 12.4f, 8 }, { 4.6f, 12.6f } });
        case Glyph::muted: pen.line({ { 2.6f, 2.6f }, { 13.4f, 13.4f } }); [[fallthrough]];
        case Glyph::microphone: {
            const Rect arc = pen.at({ 8, 7.4f, 4.1f, 0 });
            pen.frame({ 5.5f, 1.9f, 5, 7.4f }, 2.5f);
            pen.stroke(Path().arc({ arc.x, arc.y }, arc.w, 0, std::numbers::pi_v<float>));
            return pen.line({ { 8, 11.5f }, { 8, 14 } }), pen.line({ { 5.5f, 14 }, { 10.5f, 14 } });
        }
        case Glyph::terminal:
            pen.frame({ 1.8f, 2.8f, 12.4f, 10.4f }, 2);
            return pen.line({ { 4.4f, 6 }, { 6.8f, 8 }, { 4.4f, 10 } }), pen.line({ { 8.4f, 10 }, { 11.4f, 10 } });
        case Glyph::copy: return pen.frame({ 5.4f, 5.2f, 8.6f, 8.6f }, 1.6f), pen.line({ { 3.6f, 10.6f }, { 2, 10.6f }, { 2, 2.2f }, { 10.4f, 2.2f }, { 10.4f, 3.6f } });
        case Glyph::open:
            pen.line({ { 7.2f, 2.4f }, { 2.2f, 2.4f }, { 2.2f, 13.6f }, { 13.4f, 13.6f }, { 13.4f, 8.4f } });
            return pen.line({ { 9.6f, 2.4f }, { 13.4f, 2.4f }, { 13.4f, 6.2f } }), pen.line({ { 13.2f, 2.6f }, { 7.6f, 8.2f } });
        case Glyph::arrow: return pen.line({ { 4.8f, 3.6f }, { 12.2f, 3.6f }, { 12.2f, 11 } }), pen.line({ { 12, 3.8f }, { 3.8f, 12 } });
        case Glyph::close: return pen.line({ { 4.3f, 4.3f }, { 11.7f, 11.7f } }), pen.line({ { 11.7f, 4.3f }, { 4.3f, 11.7f } });
        case Glyph::check: return Pen{ canvas, box, ink, 1.55f }.line({ { 3.2f, 8.4f }, { 6.5f, 11.7f }, { 12.8f, 4.6f } });
    }
}

void draw_service(ui::Canvas & canvas, Rect box, std::string_view name, bool page, ui::Color ink, ui::Color paper) {
    if (!canvas.shows(box)) return;
    const auto is = [&](std::string_view part) { return find_ascii(name, part) != std::string_view::npos; };
    const Pen  pen{ canvas, box, ink, 0.85f }, cut{ canvas, box, paper, 0.7f };
    if (is("slack")) {
        // Four long and four short bars.
        for (const Rect r : { Rect{ 4.8f, 1.2f, 2.4f, 6 }, { 8.8f, 4.8f, 6, 2.4f }, { 8.8f, 8.8f, 2.4f, 6 }, { 1.2f, 8.8f, 6, 2.4f },
                              { 1.2f, 4.8f, 2.4f, 2.4f }, { 8.8f, 1.2f, 2.4f, 2.4f }, { 12.4f, 8.8f, 2.4f, 2.4f }, { 4.8f, 12.4f, 2.4f, 2.4f } })
            pen.fill(r, 1.2f);
    } else if (is("teams")) {
        pen.fill({ 1.2f, 3.6f, 9.6f, 9.6f }, 1.8f);
        cut.fill({ 3.5f, 5.9f, 5, 1.5f }, 0.4f), cut.fill({ 5.25f, 7, 1.5f, 4 }, 0.4f);
        pen.disc({ 13.1f, 4.4f }, 1.7f), pen.fill({ 11.8f, 7, 2.9f, 4.9f }, 1.4f);
    } else if (is("zoom")) {
        pen.fill({ 1.2f, 1.2f, 13.6f, 13.6f }, 3.8f);
        cut.fill({ 3.2f, 5.5f, 6.6f, 5 }, 1.1f), cut.shape({ { 10.6f, 7.1f }, { 12.9f, 5.6f }, { 12.9f, 10.4f }, { 10.6f, 8.9f } });
    } else if (is("webex")) {
        pen.disc({ 8, 8 }, 6.6f);
        Pen{ canvas, box, paper, 1.35f }.line({ { 4.6f, 6 }, { 6.3f, 10.6f }, { 8, 7.2f }, { 9.7f, 10.6f }, { 11.4f, 6 } });
    } else if (page && !is("meet")) {
        canvas.symbol(box, "globe", 15.5f, ink);
    } else {
        pen.fill({ 1.2f, 3.6f, 9.4f, 8.8f }, 1.9f);
        pen.shape({ { 11.4f, 6.8f }, { 14.6f, 4.8f }, { 14.6f, 11.2f }, { 11.4f, 9.2f } });
    }
}

}  // namespace cex
