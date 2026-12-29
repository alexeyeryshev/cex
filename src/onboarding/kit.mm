#include "kit.hpp"

#include "../base/apple.h"

#import <CoreGraphics/CoreGraphics.h>

namespace cex::guide {
namespace {

constexpr Look make_look(bool dark) {
    const auto c = [dark](uint32_t in_dark, uint32_t in_light) { return ui::rgb(dark ? in_dark : in_light); };
    return {
        .dark = dark,
        .base = c(0x161616, 0xffffff), .page = c(0x080808, 0xfafafa), .layer1 = c(0x242424, 0xfafafa), .layer2 = c(0x2e2e2e, 0xf2f2f2), .layer3 = c(0x3a3a3a, 0xeeeeee),
        .layer4 = c(0x5c5c5c, 0xdbdbdb), .contrast = c(0x5c5c5c, 0x242424), .raised = c(0x191919, 0xffffff), .line = c(0x282828, 0xdbdbdb),
        .text = c(0xfafafa, 0x161616), .muted = c(0xaeaeae, 0x5c5c5c), .faint = c(0x808080, 0x6e6e6e), .strong = c(0xededed, 0x171717), .icon = c(0xdbdbdb, 0x3a3a3a),
        .accent = c(0x3b5cf6, 0x3b5cf6), .focus = c(0xa2bcff, 0x7698fd), .ember = c(0xfc533a, 0xfc533a), .ember_top = c(0xededed, 0xef442a), .ember_high = c(0xff917b, 0xda3319), .ember_low = c(0x742216, 0xffb7a6),
        .ok = c(0x6bd586, 0x198b43), .ok_back = c(0x14361d, 0xe7f9ea), .ok_line = c(0x1d783c, 0xb8e9c1),
        .warning = c(0xf2cf76, 0xcb9f34), .warning_back = c(0x4b4025, 0xfefaec),
        .danger = c(0xf17471, 0xb82d35), .danger_back = c(0x461516, 0xfceceb), .danger_line = c(0x97252b, 0xf2bbb7),
        .bubble = c(0x0c2a74, 0xeaf2ff), .bubble_line = c(0x204cb1, 0xb4d2ff),
        .title = type::make(26, 32, dark ? 550 : 600, -.35f), .name = type::make(13, 20, dark ? 560 : 600, -.04f),
    };
}
// Gold on brown, or on white. The embers are gold too.
constexpr Look make_holy(bool dark) {
    const auto c = [dark](uint32_t in_dark, uint32_t in_light) { return ui::rgb(dark ? in_dark : in_light); };
    Look       l = make_look(dark);
    l.base = c(0x1d1209, 0xffffff), l.page = c(0x0d0905, 0xf8f6f1), l.raised = c(0x22160b, 0xffffff), l.line = c(0x38260f, 0xdfd6c6);
    l.layer1 = c(0x2c1d0e, 0xfaf8f3), l.layer2 = c(0x382613, 0xf4f0e7), l.layer3 = c(0x473119, 0xeee9de), l.layer4 = c(0x6a4e2c, 0xdcd4c4);
    l.text = c(0xfbf0da, 0x1e1509), l.muted = c(0xc2aa83, 0x625442), l.faint = c(0xa48b65, 0x6e604b), l.strong = c(0xf4e4c2, 0x1e1509), l.icon = c(0xe6d2a8, 0x44372a);
    l.accent = l.contrast = c(0xd9a136, 0xc99426), l.on_accent = l.on_contrast = ui::rgb(0x231404), l.focus = c(0xffd982, 0xb07a14);
    l.ember = c(0xf0ae3c, 0xd8920f), l.ember_top = c(0xfff4d6, 0xc27a00), l.ember_high = c(0xffd982, 0xa56400), l.ember_low = c(0x754212, 0xf6dba0);
    l.title.font = { .size = 27, .cinzel = true }, l.holy = true;
    return l;
}

void add_box(CGContextRef cg, CGRect r, float radius) {
    const CGFloat corner = std::min({ static_cast<CGFloat>(radius), r.size.width / 2, r.size.height / 2 });
    const Cf<CGPathRef> path(CGPathCreateWithRoundedRect(r, corner, corner, nullptr));
    CGContextAddPath(cg, path.get());
}
// Pictures copy about ten times faster on whole pixels. This moves the origin there, and the unit is one pixel after it. y goes up.
void count_pixels(CGContextRef cg, Point origin) {
    const CGPoint p = CGContextConvertPointToDeviceSpace(cg, { origin.x, origin.y }), on = CGContextConvertPointToUserSpace(cg, { std::round(p.x), std::round(p.y) });
    const CGFloat pixel = CGContextConvertSizeToUserSpace(cg, { 1, 0 }).width;
    CGContextTranslateCTM(cg, on.x, on.y);
    CGContextScaleCTM(cg, pixel, -pixel);
}
// `at` is the top left corner in pixels below the origin.
void copy(CGContextRef cg, Point at, const ui::Image & picture) {
    if (const Size size = picture.pixels(); picture) CGContextDrawImage(cg, CGRectMake(at.x, -at.y - size.h, size.w, size.h), picture.cg());
}
Cf<CGColorRef> cg_color(Color c) { return Cf<CGColorRef>(CGColorCreateSRGB(c.r, c.g, c.b, c.a)); }

// The blur around one corner of a box, in pixels. The other corners are its mirror images, and the sides go on like its ends.
struct Corner {
    float              dy, strength, reach, shrink;  // A wide blur is slow and has no fine parts, so it comes from a small picture.
    Size               half;
    size_t             w, h;
    std::vector<float> cover;

    Corner(Size box, float radius, const Drop & d) : dy(d.dy), strength(d.strength), reach(std::ceil(1.1f * d.blur) + 2), shrink(std::max(std::floor(d.blur / 12), 1.f)), half{ std::min(box.w / 2, reach + radius), std::min(box.h / 2, reach + radius) },
        w(static_cast<size_t>((reach + half.w) / shrink) + 2), h(static_cast<size_t>((reach + half.h) / shrink) + 2) {
        std::vector<uint8_t>   pixels(w * h);
        const Cf<CGContextRef> cg(CGBitmapContextCreate(pixels.data(), w, h, 8, w, nullptr, static_cast<uint32_t>(kCGImageAlphaOnly)));
        constexpr CGFloat      kFar = 16384;  // The box itself is far away, so only its shadow is in the picture.
        CGContextScaleCTM(cg.get(), 1 / shrink, 1 / shrink);
        CGContextSetShadowWithColor(cg.get(), CGSizeMake(kFar / shrink, 0), d.blur / shrink, cg_color(ui::kBlack).get());
        add_box(cg.get(), CGRectMake(reach - kFar, static_cast<float>(h) * shrink - reach - 2 * half.h, 2 * half.w, 2 * half.h), radius);
        CGContextFillPath(cg.get());
        cover.assign_range(pixels | std::views::transform([this](uint8_t v) { return static_cast<float>(v) / 255 * strength; }));
    }
    // Where `n` pixels in a row of the real box are in the picture: a pixel, and the part of the next one.
    using Places = std::vector<std::pair<size_t, float>>;
    [[nodiscard]] Places places(float from, float n, float size, float most) const {
        Places out;
        for (float x = from + .5f; x < from + n; ++x) {
            const float at = std::max((std::min({ x, size - x, most }) + reach) / shrink - .5f, 0.f);
            out.emplace_back(static_cast<size_t>(at), at - std::floor(at));
        }
        return out;
    }
};
// The blurs around a box, as masks for any color: strips above, below, left, and right of it, and a little under its round corners.
std::vector<Pictures::Part> blurred(Size box, float radius, std::span<const Drop> drops) {
    std::vector<Corner> corners;
    float               up = 0, down = 0, aside = 0;
    for (const Drop & d : drops) {
        const Corner & c = corners.emplace_back(box, radius, d);
        up = std::max(up, c.reach - d.dy), down = std::max(down, c.reach + d.dy), aside = std::max(aside, c.reach);
    }
    const float in = std::min({ std::ceil(.3f * radius) + 2, std::floor(box.w / 2), std::floor(box.h / 2) }), side = box.h - 2 * in;
    std::vector<Pictures::Part> out;
    for (const Rect & r : { Rect{ -aside, -up, box.w + 2 * aside, up + in }, Rect{ -aside, box.h - in, box.w + 2 * aside, down + in }, Rect{ -aside, in, aside + in, side }, Rect{ box.w - in, in, aside + in, side } }) {
        if (r.empty()) continue;
        const auto         w = static_cast<size_t>(r.w), h = static_cast<size_t>(r.h);
        std::vector<float> clear(w * h, 255), row;  // In a mask, 0 paints and 255 does not.
        for (const Corner & c : corners) {
            const Corner::Places columns = c.places(r.x, r.w, box.w, c.half.w);
            row.resize(c.w);
            for (auto to = clear.begin(); const auto & [y, low] : c.places(r.y - c.dy, r.h, box.h, c.half.h)) {
                for (size_t x = 0; x < c.w; ++x) row[x] = c.cover[y * c.w + x] * (1 - low) + c.cover[(y + 1) * c.w + x] * low;
                for (const auto & [x, right] : columns) *to++ *= 1 - row[x] * (1 - right) - row[x + 1] * right;
            }
        }
        const Cf<CFMutableDataRef> data(CFDataCreateMutable(nullptr, 0));
        CFDataSetLength(data.get(), static_cast<CFIndex>(clear.size()));
        std::ranges::transform(clear, CFDataGetMutableBytePtr(data.get()), [](float v) { return static_cast<uint8_t>(v + .5f); });
        const Cf<CGDataProviderRef> provider(CGDataProviderCreateWithCFData(data.get()));
        out.push_back({ { r.x, r.y }, ui::Image(Cf<CGImageRef>(CGImageMaskCreate(w, h, 8, 8, w, provider.get(), nullptr, false)).get()) });
    }
    return out;
}

Point hex_corner(int i, Point middle, float radius) {
    const float a = (static_cast<float>(i) / 6 - 0.25f) * kTurn;
    return { middle.x + radius * std::cos(a), middle.y + radius * std::sin(a) };
}
Point between(Point a, Point b, float t) { return { std::lerp(a.x, b.x, t), std::lerp(a.y, b.y, t) }; }

// A hexagon with round corners.
ui::Path hex_path(Point middle, float radius, float corner) {
    ui::Path    path;
    const float cut = std::min(corner / radius, 0.4f);
    for (int i = 0; i < 6; ++i) {
        const Point at = hex_corner(i, middle, radius), from = between(at, hex_corner(i + 5, middle, radius), cut), to = between(at, hex_corner(i + 1, middle, radius), cut);
        (i ? path.line(from) : path.move(from)).quad(at, to);
    }
    return path.close();
}

// The icons are lines on a grid of 16 units.
ui::Path icon_path(Icon icon) {
    ui::Path p;
    switch (icon) {
        case Icon::none: break;
        case Icon::arrow: return p.move({ 2.5f, 8 }).line({ 13.5f, 8 }).move({ 9, 3.5f }).line({ 13.5f, 8 }).line({ 9, 12.5f });
        case Icon::check: return p.move({ 3.536f, 8.179f }).line({ 6.393f, 11.75f }).line({ 12.464f, 4.25f });
        case Icon::cursor: return p.move({ 5.5f, 2.5f }).line({ 10.5f, 2.5f }).move({ 8, 2.5f }).line({ 8, 13.5f }).move({ 5.5f, 13.5f }).line({ 10.5f, 13.5f });
        case Icon::microphone:
            p.rect({ 5.5f, 1.5f, 5, 8 }, 2.5f).move({ 12.5f, 7 }).line({ 12.5f, 7.5f }).arc({ 8, 7.5f }, 4.5f, 0, kPi).line({ 3.5f, 7 });
            return p.move({ 8, 12 }).line({ 8, 14.5f }).move({ 5.5f, 14.5f }).line({ 10.5f, 14.5f });
        case Icon::keyboard:
            p.rect({ 1.5f, 3.5f, 13, 9 }, 1.5f).move({ 5.5f, 9.5f }).line({ 10.5f, 9.5f });
            for (const float x : { 4.5f, 7.5f, 10.5f }) p.move({ x, 6.5f }).line({ x + 1, 6.5f });
            return p;
        case Icon::lock: return p.rect({ 3.5f, 7, 9, 7 }, 1).move({ 5.5f, 7 }).line({ 5.5f, 4.5f }).arc({ 8, 4.5f }, 2.5f, kPi, kTurn).line({ 10.5f, 7 }).move({ 8, 10 }).line({ 8, 11.5f });
    }
    return p;
}

constexpr float kKeyHeight = 22, kTrayPad = 3;
float key_width(std::string_view label) { return std::max(width(label, type::cap) + 13, kKeyHeight); }

}  // namespace
static void draw_tray(ui::Canvas & to, const Look & c, std::span<const std::string> keys, float press);

float light_of(float v) { return v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f); }
float value_of(float light) { return light <= 0.0031308f ? 12.92f * std::max(light, 0.f) : 1.055f * std::pow(std::min(light, 1.f), 1 / 2.4f) - 0.055f; }
Color blend(Color a, Color b, float t) {
    if (t <= 0 || t >= 1) return t <= 0 ? a : b;
    const auto part = [t](float x, float y) { return value_of(std::lerp(light_of(x), light_of(y), t)); };
    return { part(a.r, b.r), part(a.g, b.g), part(a.b, b.b), std::lerp(a.a, b.a, t) };
}

// The primary color with the farthest way from the surface to the ink decides.
static std::pair<float, float> farthest(Color on, Color ink) {
    return std::ranges::max({ std::pair{ on.r, ink.r }, { on.g, ink.g }, { on.b, ink.b } }, {}, [](const auto & c) { return std::abs(c.second - c.first); });
}
float cover_like(Color on, Color ink, float light) {
    const auto [from, to] = farthest(on, ink);
    return from == to ? light : (value_of(std::lerp(light_of(from), light_of(to), clamp01(light))) - from) / (to - from);
}
float light_like(Color on, Color ink, float cover) {
    const auto [from, to] = farthest(on, ink);
    return from == to ? cover : (light_of(std::lerp(from, to, clamp01(cover))) - light_of(from)) / (light_of(to) - light_of(from));
}

const Look & look(bool dark, Skin skin) {
    static constexpr Look kLooks[]{ make_look(true), make_look(false), make_holy(true), make_holy(false) };
    return kLooks[(skin == Skin::holy ? 2 : 0) + (dark ? 0 : 1)];
}
Hue Look::hue(Tint t) const {
    static constexpr uint32_t kHues[][6]{
        { 0x18409b, 0x89b5ff, 0x034cff, 0xc8e0ff, 0x1251ec, 0x034cff },  // cobalt
        { 0x573859, 0xdca2e0, 0xedb2f1, 0xf5cff7, 0x95429c, 0xa753ae },  // lilac
        { 0x573300, 0xf1a10d, 0xffb224, 0xffe3a2, 0xad5700, 0xffb224 },  // amber
        { 0x2d572b, 0x9dde99, 0xc8ffc4, 0xadf2a8, 0x318430, 0x9ff29a },  // mint
        { 0x63332d, 0xe2a8a0, 0xffd6d0, 0xffcdc5, 0x9c665f, 0xaf7871 },  // coral
        { 0x0c3768, 0x51a8ff, 0x0091ff, 0xcde6fd, 0x0069db, 0x0091ff },  // blue
        { 0x4a4a21, 0xdbdda0, 0xfdffca, 0xe9eb9a, 0x7c7c2c, 0xdcde8d },  // yuzu
    };
    const uint32_t * const h = kHues[static_cast<size_t>(t)] + (dark ? 0 : 3);
    return { ui::rgb(h[0]), ui::rgb(h[1]), ui::rgb(h[2]) };
}
Color Look::glow(float heat) const {
    const float h = clamp01(heat) * 3;
    return h < 1 ? blend(ember_low, ember, h) : h < 2 ? blend(ember, ember_high, h - 1) : blend(ember_high, ember_top, h - 2);
}

float width(std::string_view text, const Type & t) { return ui::text_width(text, t.font); }
constexpr float kIconRoom = 22;
float width(std::string_view label, const ButtonLook & b) { return 2 * b.pad + (b.icon != Icon::none ? kIconRoom : 0) + width(label, b.font) + (b.arrow > 0 ? b.gap + b.arrow : 0); }

std::vector<std::string_view> wrap(std::string_view text, const Type & t, float max) {
    std::vector<std::string_view> lines;
    size_t                        start = 0, fit = 0;
    for (size_t at = 0; at < text.size();) {
        const size_t end = std::min(text.find_first_of(" \n", at), text.size());
        if (fit > start && width(text.substr(start, end - start), t) > max) lines.push_back(text.substr(start, fit - start)), start = at;
        fit = end;
        if (end < text.size() && text[end] == '\n') lines.push_back(text.substr(start, end - start)), start = fit = end + 1;
        at = end + 1;
    }
    if (fit > start || lines.empty()) lines.push_back(text.substr(start, fit - start));
    if (lines.size() < 2 || lines.back().contains(' ')) return lines;
    // The last word is alone. The word before it comes along if both fit.
    std::string_view & above = lines[lines.size() - 2], & last = lines.back();
    const size_t       cut = above.rfind(' ');
    if (cut == above.npos || above.data() + above.size() + 1 != last.data() || last.data()[-1] != ' ') return lines;
    const std::string_view both(above.data() + cut + 1, static_cast<size_t>(last.data() + last.size() - above.data()) - cut - 1);
    if (width(both, t) <= max) last = both, above = above.substr(0, cut);
    return lines;
}

// --- Pictures ---------------------------------------------------------------------------------------------------

const std::vector<Pictures::Part> & Pictures::get(const Key & key, const Fn<std::vector<Part>()> & make) {
    const auto [entry, fresh] = made_.try_emplace(key);
    if (fresh) entry->second.parts = make();
    entry->second.used = true;
    return entry->second.parts;
}
void Pictures::end_frame() {
    std::erase_if(made_, [](auto & e) { return !std::exchange(e.second.used, false); });
}

void Pen::cast(Rect surface, float radius, std::initializer_list<Drop> drops, Color ink, float alpha) {
    const CGContextRef cg = ui.canvas().cg();
    alpha *= now_.alpha * now_.tone;
    if (!cg || alpha < 0.004f || surface.empty()) return;
    const float   scale = ui.canvas().scale(), zoom = scale * now_.scale;
    const Size    box{ std::round(surface.w * scale), std::round(surface.h * scale) }, now{ std::round(surface.w * zoom), std::round(surface.h * zoom) };
    Pictures::Key key{ box.w, box.h, radius, scale };
    for (const Drop & d : drops) key.insert(key.end(), { d.dy, d.blur, d.strength });
    const auto & strips = pictures_.get(key, [&] {
        std::vector<Drop> all(drops);
        for (Drop & d : all) d.dy = std::round(d.dy * scale), d.blur *= scale;
        return blurred(box, radius * scale, all);
    });
    CGContextSaveGState(cg);
    CGContextSetAlpha(cg, 1);
    CGContextSetFillColorWithColor(cg, cg_color(fade(ink, alpha)).get());
    count_pixels(cg, { surface.x, surface.y });
    // A surface that grows a little keeps its pictures. Each quarter of them stays at its corner then.
    const Point     more{ now.w - box.w, now.h - box.h }, middle{ std::round(now.w / 2), std::round(now.h / 2) };
    constexpr float kFar = 1e5f;
    for (int quarter = 0; quarter < (more == Point{} ? 1 : 4); ++quarter) {
        const Point side{ static_cast<float>(quarter % 2), static_cast<float>(quarter / 2) };
        CGContextSaveGState(cg);
        if (more != Point{}) CGContextClipToRect(cg, CGRectMake(middle.x - kFar * (1 - side.x), -middle.y - kFar * side.y, kFar, kFar));
        for (const auto & [at, image] : strips) copy(cg, at + Point{ side.x * more.x, side.y * more.y }, image);
        CGContextRestoreGState(cg);
    }
    CGContextRestoreGState(cg);
}

// --- The pen ----------------------------------------------------------------------------------------------------

Pen::Group::Group(Pen & p, const State & next) : pen_(p), before_(std::exchange(p.now_, next)), area_(p.ui.canvas().area()) {
    const CGContextRef cg = p.ui.canvas().cg();
    if (!cg) return;
    const Point to{ (next.move.x - before_.move.x) / before_.scale, (next.move.y - before_.move.y) / before_.scale };
    const float k = next.scale / before_.scale;
    CGContextSaveGState(cg);
    CGContextTranslateCTM(cg, to.x, to.y);
    CGContextScaleCTM(cg, k, k);
    p.ui.canvas().set_area({ (area_.x - to.x) / k, (area_.y - to.y) / k, area_.w / k, area_.h / k });
    CGContextSetAlpha(cg, next.cover);
    // Text on whole pixels would jump while its group moves.
    CGContextSetShouldSubpixelQuantizeFonts(cg, false);
    CGContextSetAllowsFontSubpixelQuantization(cg, false);
}
Pen::Group::~Group() {
    pen_.now_ = before_;
    if (const CGContextRef cg = pen_.ui.canvas().cg()) CGContextRestoreGState(cg), pen_.ui.canvas().set_area(area_);
}
Pen::Group Pen::pose(const Pose & q, Point about) {
    // Text is slow if its letters stand on new parts of a pixel in each frame. So things move in steps of 1/8 point, which are too small to see.
    const auto step = [](float v) { return std::round(8 * v) / 8; };
    State      next = now_;
    next.move  = placed({ about.x * (1 - q.scale) + q.dx, about.y * (1 - q.scale) + q.dy });
    next.move  = { step(next.move.x), step(next.move.y) };
    next.scale *= std::max(q.scale, 0.001f);
    if (q.alpha < 1) next.alpha *= clamp01(q.alpha), next.cover = std::max(next.alpha, cover_like(c.page, c.text, next.alpha));
    return { *this, next };
}
Pen::Group Pen::dim(Color on, float alpha) {
    State next = now_;
    next.on = on, next.tone = clamp01(alpha);
    return { *this, next };
}

Color Pen::toned(Color ink) const {
    if (now_.tone < 1) ink = ink.a < 1 ? fade(ink, now_.tone) : mix(now_.on, ink, now_.tone);
    if (now_.alpha < 1) ink.a = cover_like(c.page, ink, light_like(c.page, ink, ink.a) * now_.alpha) / now_.cover;
    return ink;
}

void Pen::text(Point at, std::string_view s, const Type & t, Color ink, Align align, float room) {
    ui.canvas().text({ at.x - room * (align == Align::left ? 0 : align == Align::center ? 0.5f : 1), at.y, room, t.line }, s, t.font, toned(ink), align);
}
void Pen::say(Point at, std::string_view s, const Type & t, Color ink, Align align, ui::Here here) {
    text(at, s, t, ink, align);
    tell(at, s, t, align, here);
}
void Pen::title(Point at, std::string_view s, Align align, ui::Here here) {
    if (!c.holy) return say(at, s, c.title, c.text, align, here);
    const auto [top, bottom] = ui::title_gold(c.dark);
    const float w            = width(s, c.title) + 2;
    ui.canvas().text({ at.x - w * (align == Align::left ? 0 : align == Align::center ? 0.5f : 1), at.y, w, c.title.line }, s, c.title.font, ui::Gradient{ toned(top), toned(bottom) }, align);
    tell(at, s, c.title, align, here);
}
void Pen::tell(Point at, std::string_view s, const Type & t, Align align, ui::Here here) {
    if (s.empty() || !ui.drawing()) return;
    const float w = width(s, t);
    touch({ at.x - w * (align == Align::left ? 0 : align == Align::center ? 0.5f : 1), at.y, w, t.line }, { .label = s, .role = "text", .enabled = false }, here);
}
void Pen::icon(Icon i, Point at, float size, Color ink) {
    if (!ui.drawing() || i == Icon::none) return;
    const auto group = pose({ .scale = size / 16, .dx = at.x, .dy = at.y });
    stroke(icon_path(i), ink, 1);
}
Rect Pen::snapped(Rect r) const {
    const float k    = ui.canvas().scale();
    const auto  snap = [&](float x, float y) { const Point at = placed({ x, y }); return Point{ (std::round(at.x * k) / k - now_.move.x) / now_.scale, (std::round(at.y * k) / k - now_.move.y) / now_.scale }; };
    const Point from = snap(r.x, r.y), to = snap(r.right(), r.bottom());
    return { from.x, from.y, to.x - from.x, to.y - from.y };
}
void Pen::pixels(Point at, const ui::Image & picture, bool light) {
    const CGContextRef cg = ui.canvas().cg();
    if (!cg) return;
    CGContextSaveGState(cg);
    if (light) CGContextSetBlendMode(cg, c.dark ? kCGBlendModePlusLighter : kCGBlendModeMultiply);
    count_pixels(cg, at);
    copy(cg, {}, picture);
    CGContextRestoreGState(cg);
}

void Pen::lift(Rect r, float radius, Lift lift, Color on) {
    if (!ui.drawing()) return;
    struct Shade {
        float dy, blur, dark, light;
    };
    static constexpr Shade kShades[]{ { 1, 2, .4f, .102f }, { 1, 2, .4f, .2f }, { 1, 2, .302f, .04f }, { 4, 8, .302f, .078f } };
    const bool  key = lift <= Lift::contrast, contrast = lift == Lift::contrast;
    const Shade s = kShades[static_cast<size_t>(lift)];
    const Drop  near{ s.dy, key && !c.dark ? 1.5f : s.blur, c.dark ? s.dark : s.light };
    key ? cast(r, radius, { near }, ui::kBlack) : cast(r, radius, { { 2 * s.dy, 2 * s.blur, c.dark ? s.dark : .039f }, near }, ui::kBlack);
    const float ring = contrast ? .4f : key ? (c.dark ? .2f : .141f) : c.dark ? .161f : .122f;
    border(r.inset(-0.5f), radius + 0.5f, contrast && !c.dark ? c.icon : c.dark ? ui::gray(255, ring) : ui::gray(0, ring), 1);
    if (c.dark) border(r.moved(0, -0.5f), radius, mix(c.line_on(on, ring), ui::kWhite, contrast ? .302f : key ? .102f : .059f), 1);
}
void Pen::sheet(Rect r, float radius) {
    lift(r, radius, Lift::floating, c.page);
    box(r, radius, sheet(), c.line);
}

void Pen::flash(Rect r, float radius, Color ink, float alpha) {
    const CGContextRef cg = ui.canvas().cg();
    if (!cg || alpha < 0.01f) return;
    // Light changes the paper as a fill does, but not the letters, because the canvas mixes values. So each value v becomes factor * v + more, which is
    // right for both.
    Color       factor, more;
    const float light = light_like(sheet(), ink, alpha);
    for (float Color::* const part : { &Color::r, &Color::g, &Color::b }) {
        const float paper = sheet().*part, letter = c.text.*part, lit = value_of(std::lerp(light_of(letter), light_of(ink.*part), light));
        factor.*part = (std::lerp(paper, ink.*part, alpha) - lit) / (paper - letter);
        more.*part   = lit - factor.*part * letter;
    }
    CGContextSaveGState(cg);
    CGContextSetBlendMode(cg, kCGBlendModeMultiply);
    ui.canvas().fill(r, factor, radius);
    CGContextSetBlendMode(cg, kCGBlendModePlusLighter);
    ui.canvas().fill(r, more, radius);
    CGContextRestoreGState(cg);
}

ui::Touch Pen::touch(Rect r, const ui::TouchOptions & o, ui::Here here) {
    if (!live) return {};
    const Point p = placed({ r.x, r.y });
    return ui.touch({ p.x, p.y, r.w * now_.scale, r.h * now_.scale }, o, here);
}
bool Pen::button(Point at, std::string_view label, const ButtonLook & b, std::optional<Color> on, ui::Here here) {
    const Rect      r{ at.x, at.y, width(label, b), b.height };
    const ui::Touch t = touch(r, { .label = label }, here);
    if (!ui.drawing()) return t.clicked;
    const Color back = on.value_or(c.page);
    const float over = t.press ? (c.dark ? .102f : .078f) : t.hover ? (c.dark ? .059f : .039f) : 0;
    Color       ink  = c.text;
    if (b.kind == Kind::contrast) {
        lift(r, b.radius, Lift::contrast, back);
        const Color face = mix(c.contrast, c.dark ? ui::kBlack : ui::kWhite, t.press ? (c.dark ? .4f : .24f) : t.hover ? (c.dark ? .24f : .122f) : 0);
        shade(r, mix(face, ui::kWhite, .2f), face, b.radius);
        ink = c.on_contrast;
    } else if (b.kind == Kind::neutral) {
        lift(r, b.radius, Lift::neutral, back);
        fill(r, c.line_on(c.dark ? mix(back, ui::kWhite, .059f) : ui::kWhite, over), b.radius);
    } else {
        if (over > 0) fill(r, c.line_on(back, over), b.radius);
        ink = b.kind == Kind::plain ? c.text : b.kind == Kind::quiet ? c.muted : c.faint;
    }
    icon(b.icon, { r.x + b.pad, r.center().y - 8 }, 16, ink);
    text({ r.x + b.pad + (b.icon != Icon::none ? kIconRoom : 0), r.y + (r.h - b.font.line) / 2 }, label, b.font, ink);
    if (b.arrow > 0) icon(Icon::arrow, { r.right() - b.pad - b.arrow, r.y + (r.h - b.arrow) / 2 }, b.arrow, ink);
    return t.clicked;
}
void Pen::radio(Point at, bool on) {
    const Rect r{ at.x, at.y, 16, 16 };
    if (!on) return border(r, 8, c.line_on(c.base, .2f), 0.5f);
    const Color top = mix(c.accent, ui::kWhite, .2f);
    shade(r, c.line_on(top, .2f), c.line_on(c.accent, .2f), 8);
    shade(r.inset(0.5f), top, c.accent, 7.5f);
    cast(r.inset(5), 3, { { .5f, 1, .3f } }, ui::kBlack);
    fill(r.inset(5), c.on_accent, 3);
}
void Pen::badge(Point right, std::string_view label) {
    const float w = 8 + width(label, type::small_strong);
    box({ right.x - w, right.y, w, 16 }, 2, c.layer2, c.line_on(c.layer2, .102f));
    say({ right.x - w + 4, right.y + 2 }, label, type::small_strong, c.muted);
}

// --- Keys -------------------------------------------------------------------------------------------------------

static void draw_tray(ui::Canvas & to, const Look & c, std::span<const std::string> keys, float press) {
    const Color top = c.dark ? c.page : blend(c.layer4, c.layer3, .35f), bottom = c.dark ? blend(c.base, c.layer1, .7f) : blend(c.layer3, c.layer2, .6f);
    const Rect  r{ 0, 0, Pen::tray_width(keys), kKeyHeight + 2 * kTrayPad }, well = r.inset(0.5f);
    to.fill(r, c.line_on(bottom, .07f), 7.5f);
    to.fill(well, ui::Gradient{ top, bottom }, 7);
    {
        // The keys are in a hole, so the edge above them throws a shadow.
        const auto cut  = to.clip(well, 7);
        const auto cast = to.shadow({ ui::rgb(0, c.dark ? .6f : .14f), 2.5f, 1 });
        to.fill(ui::Path().rect(well.inset(-20)).rect(well, 7), ui::kBlack, true);
    }
    // A key: its light rim, its face, and the dark side below the face. It goes down by one point.
    const Color rim = c.dark ? blend(c.layer3, c.layer4, .35f) : ui::kWhite, side = c.dark ? c.page : blend(blend(c.layer4, c.faint, .28f), c.warning, .05f);
    const Color face = c.dark ? blend(c.base, c.layer1, .6f) : blend(c.layer2, c.warning_back, .35f), ink = blend(c.text, c.dark ? c.faint : c.muted, .15f);
    const float cast = c.dark ? .5f : .12f;
    for (float x = kTrayPad; const std::string & key : keys) {
        const Rect cap{ x, kTrayPad + press, key_width(key), kKeyHeight - press }, top_side{ cap.x + 0.5f, cap.y + 0.5f, cap.w - 1, kKeyHeight - 2 };
        for (const Drop & d : { Drop{ 1.5f, 3, cast * (1 - press) }, Drop{ .5f, 2, cast * press }, Drop{ .5f, .5f, c.dark ? .8f : .2f } }) {
            const auto shadow = to.shadow({ ui::rgb(0, d.strength), d.blur, d.dy });
            to.fill(cap, side, 4.5f);
        }
        to.fill(cap, ui::Gradient{ rim, side }, 4.5f);
        to.fill(top_side, ui::Gradient{ mix(face, ui::kWhite, .03f * (1 - press)), mix(face, ui::kBlack, .02f + .06f * press) }, 4);
        to.text({ top_side.center().x - 50, top_side.y + 3, 100, type::cap.line }, key, type::cap.font, ink, Align::center);
        x += cap.w + kTrayPad;
    }
}

float Pen::tray_width(std::span<const std::string> keys) {
    float w = kTrayPad;
    for (const std::string & key : keys) w += key_width(key) + kTrayPad;
    return w;
}
void Pen::tray(Point at, std::span<const std::string> keys, float press) {
    if (!ui.drawing()) return;
    const float   scale = ui.canvas().scale() * now_.scale;
    Pictures::Key key{ scale, press, static_cast<float>(c.dark) };
    for (const std::string & label : keys) key.append_range(label), key.push_back(0);
    const auto & parts = pictures_.get(key, [&] {
        std::vector<Pictures::Part> tray(1);
        tray[0].image = ui::Image::draw({ tray_width(keys), kKeyHeight + 2 * kTrayPad }, scale, [&](ui::Canvas & to) { draw_tray(to, c, keys, press); });
        return tray;
    });
    pixels(at, parts[0].image);
    touch({ at.x, at.y, tray_width(keys), kKeyHeight + 2 * kTrayPad }, { .label = join(keys, " "), .role = "text", .enabled = false });
}
void Pen::keys_line(Point middle, std::string_view before, std::span<const std::string> keys, std::string_view after, float press) {
    constexpr float kGap = 8;
    const float     lead = width(before, type::lead) + kGap, all = lead + tray_width(keys) + (after.empty() ? 0 : kGap + width(after, type::lead)), x = middle.x - all / 2, y = middle.y - type::lead.line / 2;
    say({ x, y }, before, type::lead, c.muted);
    tray({ x + lead, middle.y - kKeyHeight / 2 - kTrayPad }, keys, press);
    say({ x + lead + tray_width(keys) + kGap, y }, after, type::lead, c.muted);
}

// --- Hexagons ---------------------------------------------------------------------------------------------------

void Pen::meter(Point at, float size, float progress) {
    const Point middle{ at.x + size / 2, at.y + size / 2 };
    const float pen = std::lerp(1.2f, 2.2f, clamp01((size - 16) / 120)), radius = .44f * size;
    if (progress < 1) {
        ui::Path track;
        for (int i = 0; i < 6; ++i) i ? track.line(hex_corner(i, middle, radius)) : track.move(hex_corner(i, middle, radius));
        stroke(track.close(), fade(c.text, c.dark ? .19f : .14f), pen);
    }
    ui::Path lit;
    Point    head = hex_corner(0, middle, radius);
    lit.move(head);
    for (int i = 0; i < 6; ++i)
        if (const float part = clamp01(progress * 6 - static_cast<float>(i)); part > 0) lit.line(head = between(hex_corner(i, middle, radius), hex_corner(i + 1, middle, radius), part));
    if (progress > 0) stroke(lit, c.text, pen);
}
void Pen::logo(Point middle, float size, float age) {
    static constexpr float kReach[]{ .965f, .617f, .305f }, kTravel[]{ .12f, .22f, .45f }, kCorner[]{ .9f, .8f, .75f };
    const float            pen = .0545f * size;
    for (size_t i = 0; i < 3; ++i) {
        const float t = age - .15f * static_cast<float>(i);
        if (t <= 0) return;
        const Color    ink  = fade(c.text, clamp01(t / .08f));
        const ui::Path path = hex_path(middle, kReach[i] * size / 2 * (1 + kTravel[i] * (1 - spring(t, .36f, .12f))), pen * kCorner[i]);
        i < 2 ? stroke(path, ink, pen) : fill(path, ink);
    }
}

}  // namespace cex::guide
