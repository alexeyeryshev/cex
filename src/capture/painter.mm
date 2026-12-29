#include "painter.hpp"

#include "../base/apple.h"

#import <AppKit/AppKit.h>

namespace cex::shot {

using namespace ui;

namespace {

constexpr float kLetterHeight = 1.25f;

void draw_text(Canvas & c, const Mark & m, float scale) {
    const float size   = static_cast<float>(m.style.size) * scale;
    const Font  font   = font_of(m.style, scale);
    const Rect  box    = bounds(m, scale);
    const bool  filled = has_background(m.style.lettering);
    if (filled) {
        const float radius = m.style.lettering == Lettering::pill ? box.h / 2 : m.style.lettering == Lettering::mono_label ? 2 * scale : size * 0.22f;
        c.fill(box, rgb(m.style.color, static_cast<float>(m.style.background) / 100), radius);
    }
    const Rect line{ m.points[0].x, m.points[0].y, text_width(m.text, font) + size, size * kLetterHeight };
    if (m.style.lettering == Lettering::outlined && c.cg()) {
        // The border is under the letters and goes around them.
        const Color          color = rgb(contrast(m.style.color));
        NSColor * const      ink   = [NSColor colorWithSRGBRed:color.r green:color.g blue:color.b alpha:1];
        NSString * const     text  = ns(m.text);
        NSDictionary * const look  = @{ NSFontAttributeName : native_font(font), NSStrokeWidthAttributeName : @18, NSStrokeColorAttributeName : ink };
        CGContextSaveGState(c.cg());
        CGContextSetLineJoin(c.cg(), kCGLineJoinRound);
        NSGraphicsContext * const before = NSGraphicsContext.currentContext;
        NSGraphicsContext.currentContext = [NSGraphicsContext graphicsContextWithCGContext:c.cg() flipped:YES];
        [text drawAtPoint:NSMakePoint(line.x, line.y + (line.h - [text sizeWithAttributes:look].height) / 2) withAttributes:look];
        NSGraphicsContext.currentContext = before;
        CGContextRestoreGState(c.cg());
    }
    c.text(line, m.text, font, rgb(filled ? contrast(m.style.color) : m.style.color));
}

void draw_line(Canvas & c, const Mark & m, float width, float scale) {
    const Point a = m.points.front(), b = m.points.back(), d = a - b;
    Path        p;
    p.move(a).line(b);
    if (const float length = std::hypot(d.x, d.y); m.tool == Tool::arrow && length > 0) {
        const float head = std::min(length * 0.6f, (9 + 2.5f * static_cast<float>(m.style.size)) * scale) / length, cos = std::cos(0.55f) * head, sin = std::sin(0.55f) * head;
        p.move(b + Point{ d.x * cos - d.y * sin, d.x * sin + d.y * cos }).line(b).line(b + Point{ d.x * cos + d.y * sin, -d.x * sin + d.y * cos });
    }
    c.stroke(p, rgb(m.style.color), { .width = width });
}

void draw_step(Canvas & c, const Mark & m, float scale) {
    const float r    = step_radius(m.style, scale);
    const Rect  disc = bounds(m, scale);
    c.box(disc, rgb(m.style.color), { rgb(m.style.color == 0xffffff ? 0x171717 : 0xffffff, 0.94f), 1.8f * scale }, r, { gray(0, 0.34f), 4.5f * scale, 1.5f * scale });
    c.text(disc, std::to_string(m.number), { .size = r * (m.number < 10 ? 1.12f : 0.92f), .weight = Weight::bold }, rgb(contrast(m.style.color)), Align::center);
}

}  // namespace

void add_shape(Path & p, Shape shape, Rect r, float scale) {
    if (shape == Shape::ellipse) p.ellipse(r);
    else p.rect(r, shape == Shape::rounded ? std::min({ 22 * scale, r.w / 4, r.h / 4 }) : 0);
}

void Painter::draw_mark(Canvas & c, const Mark & m, float scale, int dim, Size picture) {
    const Style & s     = m.style;
    const float   width = static_cast<float>(s.size) * scale;
    const Rect    r     = bounds(m, scale);
    if (m.tool == Tool::text) return draw_text(c, m, scale);
    if (m.tool == Tool::step) return draw_step(c, m, scale);
    if (m.tool == Tool::line || m.tool == Tool::arrow) return draw_line(c, m, width, scale);
    Path p;
    if (m.tool == Tool::pen) {
        p.move(m.points[0]);
        for (const Point q : m.points) p.line(q);
        return c.stroke(p, rgb(s.color), { .width = width });
    }
    if (m.tool == Tool::redact) return c.fill(r, kBlack);
    if (m.tool == Tool::spotlight) p.rect({ 0, 0, picture.w, picture.h });
    if (!r.empty()) add_shape(p, s.shape, r, scale);
    if (m.tool == Tool::spotlight) return c.fill(p, gray(0, static_cast<float>(dim) / 100), true);
    if (m.tool == Tool::shape) return s.filled ? c.fill(p, rgb(s.color)) : c.stroke(p, rgb(s.color), { .width = width });
    // A highlight colors the paper and not the letters, like a real one. White and black must cover.
    if (!c.cg()) return;
    CGContextSaveGState(c.cg());
    if (s.color != 0xffffff && s.color != 0x171717) CGContextSetBlendMode(c.cg(), kCGBlendModeMultiply);
    c.fill(p, rgb(s.color, static_cast<float>(s.opacity) / 100));
    CGContextRestoreGState(c.cg());
}

// --- Areas that nobody can read ---------------------------------------------------------------------------------

Rect Painter::visible(const Mark & m) const {
    const Rect  r    = bounds(m, scale_);
    const Size  size = picture_.pixels();
    const float x = std::clamp(std::round(r.x), 0.f, size.w), y = std::clamp(std::round(r.y), 0.f, size.h);
    return { x, y, std::clamp(std::round(r.right()), 0.f, size.w) - x, std::clamp(std::round(r.bottom()), 0.f, size.h) - y };
}
Painter::Patch Painter::make_patch(const State & s, const Mark & m, size_t below, int hidden) {
    const Rect  r        = visible(m);
    const Size  size     = picture_.pixels();
    const float strength = static_cast<float>(m.style.strength);
    if (r.empty()) return {};
    Bitmap b = Bitmap::draw(static_cast<int>(r.w), static_cast<int>(r.h), [&](Canvas & c) {
        if (m.style.mask == Mask::secure) return;
        c.fill({ 0, 0, r.w, r.h }, kWhite);
        Canvas part(c, { -r.x, -r.y }, 1);
        part.image({ 0, 0, size.w, size.h }, picture_, 0, Fit::stretch);
        marks(part, s, below, hidden);
    });
    const auto beside = [](bool picture_ends) { return picture_ends ? std::nullopt : std::optional(rgba(0xffffff)); };
    if (m.style.mask == Mask::pixelate) pixelate(b, (2 + 0.24f * strength) * scale_);
    else if (m.style.mask == Mask::secure) fake_text(b, (3 + 0.23f * strength) * scale_, scale_);
    else blur(b, (1 + 0.24f * strength) * scale_, { beside(r.x == 0), beside(r.y == 0), beside(r.right() == size.w), beside(r.bottom() == size.h) });
    return { .dim = s.dim, .area = r, .image = b.image() };
}
const Painter::Patch & Painter::patch(const State & s, size_t index, int hidden) {
    const auto & mark = s.marks[index];
    const Rect   area = visible(*mark);
    std::vector<std::shared_ptr<const Mark>> below;
    for (size_t i = 0; i < index; ++i) {
        const auto & m = s.marks[i];
        if (static_cast<int>(i) != hidden && (m->tool == Tool::spotlight || bounds(*m, scale_).inset(-30 * scale_).touches(area))) below.push_back(m);
    }
    auto known = std::ranges::find(patches_, mark, &Patch::mark);
    if (known != patches_.end() && known->below == below && known->dim == s.dim) return *known;
    Patch made = make_patch(s, *mark, index, hidden);
    made.mark  = mark;
    made.below = std::move(below);
    // Drawing the marks below can move the patches, so this looks for the place only now.
    std::erase_if(patches_, [&](const Patch & p) { return p.mark == mark || std::ranges::find(s.marks, p.mark) == s.marks.end(); });
    return patches_.emplace_back(std::move(made));
}

void Painter::marks(Canvas & c, const State & s, size_t count, int hidden) {
    for (size_t i = 0; i < count; ++i) {
        const Mark & m = *s.marks[i];
        if (static_cast<int>(i) == hidden) continue;
        if (m.tool != Tool::redact || m.style.mask == Mask::black) draw_mark(c, m, scale_, s.dim, picture_.pixels());
        else if (c.cg())
            if (const Patch & p = patch(s, i, hidden); p.image) c.image(p.area, p.image, 0, m.style.mask == Mask::pixelate ? Fit::pixels : Fit::stretch);
    }
}

// --- The complete picture ---------------------------------------------------------------------------------------

float Painter::margin(const State & s, Rect part) { return s.backdrop ? std::round(std::clamp(std::min(part.w, part.h) * 0.08f, 24.f, 96.f)) : 0; }

// The backdrop is a colored sheet, and the picture is above it with a soft shadow.
static float corner(int backdrop, Rect part) { return backdrop ? std::min({ 12.f, part.w * 0.1f, part.h * 0.1f }) : 0; }

void Painter::ground(Canvas & c, int backdrop, Rect part, Rect to) {
    const Size  size    = picture_.pixels();
    const float fit     = to.w / part.w;
    const auto  content = [&] { c.image({ to.x - part.x * fit, to.y - part.y * fit, size.w * fit, size.h * fit }, picture_, 0, Fit::stretch); };
    if (!backdrop) return content();
    const Backdrop &          look     = kBackdrops[backdrop];
    const float               space    = margin({ .backdrop = backdrop }, part) * fit;
    const Rect                sheet    = to.inset(-space);
    const Color               a        = rgb(look.from), b = rgb(look.to);
    const CGFloat             colors[] = { a.r, a.g, a.b, 1, b.r, b.g, b.b, 1 };
    const Cf<CGColorSpaceRef> space_of_colors(CGColorSpaceCreateWithName(kCGColorSpaceSRGB));
    const Cf<CGGradientRef>   gradient(CGGradientCreateWithColorComponents(space_of_colors.get(), colors, nullptr, 2));
    CGContextDrawLinearGradient(c.cg(), gradient.get(), CGPointMake(sheet.x, sheet.y), CGPointMake(sheet.right(), sheet.bottom()), 0);
    const auto shadow = c.shadow({ gray(0, contrast(look.from) == 0x171717 ? 0.28f : 0.48f), space * 0.42f, space * 0.16f });
    const auto group  = c.alpha(1);  // One shadow for the picture, also if a part of it is transparent.
    const auto clip   = c.clip(to, corner(backdrop, part) * fit);
    content();
}

void Painter::draw(Canvas & c, const State & s, Rect part, Rect to, const Mark * draft, int hidden) {
    const float fit   = to.w / part.w;
    const Rect  sheet = to.inset(-margin(s, part) * fit);
    if (!c.shows(sheet)) return;
    // A large picture in a small window: each frame uses a copy that has the size of the window.
    const Size screen{ std::round(sheet.w * c.scale()), std::round(sheet.h * c.scale()) };
    if (to.w * c.scale() >= part.w) {
        const auto clip = c.clip(sheet);
        ground(c, s.backdrop, part, to);
    } else {
        if (part != small_part_ || screen != small_size_ || s.backdrop != small_backdrop_) {
            const float k = screen.w / sheet.w;
            small_        = Bitmap::draw(static_cast<int>(screen.w), static_cast<int>(screen.h), [&](Canvas & b) {
                ground(b, s.backdrop, part, { (to.x - sheet.x) * k, (to.y - sheet.y) * k, to.w * k, to.h * k });
            }).image();
            small_part_ = part, small_size_ = screen, small_backdrop_ = s.backdrop;
        }
        c.image(sheet, small_, 0, Fit::stretch);
    }
    const auto clip = c.clip(to, corner(s.backdrop, part) * fit);
    Canvas     pixels(c, { to.x - part.x * fit, to.y - part.y * fit }, fit);
    marks(pixels, s, s.marks.size(), hidden);
    if (!draft) return;
    if (draft->tool != Tool::redact || draft->style.mask == Mask::black) return draw_mark(pixels, *draft, scale_, s.dim, picture_.pixels());
    if (const Patch p = make_patch(s, *draft, s.marks.size()); p.image) pixels.image(p.area, p.image, 0, draft->style.mask == Mask::pixelate ? Fit::pixels : Fit::stretch);
}

ui::Image Painter::flatten(const State & s) {
    const Size  size  = picture_.pixels();
    const Rect  all{ 0, 0, size.w, size.h }, part = s.crop.value_or(all);
    const float space = margin(s, part);
    return Bitmap::draw(static_cast<int>(part.w + 2 * space), static_cast<int>(part.h + 2 * space), [&](Canvas & c) { draw(c, s, part, { space, space, part.w, part.h }); }).image();
}

}  // namespace cex::shot
