#include "editor.hpp"

#include "../base/files.hpp"
#include "../base/paths.hpp"
#include "../base/text.hpp"
#include "../system/apps.hpp"
#include "../system/clipboard.hpp"
#include "../ui/glass.hpp"
#include "screenshot.hpp"

#include <random>

namespace cex::shot {

using namespace ui;
using glass::ink, glass::kBody, glass::kClock, glass::kInk, glass::kInk2, glass::kInk3, glass::kLead, glass::kStrong;

enum class Option : uint8_t { color, width, shape, mask, opacity, font, lettering, background };

namespace {

constexpr float kPad = 10, kBar = 38, kButton = 28, kEdge = 5, kGap = 8, kPicture = 58, kPopTop = 54, kListRow = 32, kSlider = 108, kCropPad = 12;
constexpr float kWindowRadius = 29, kPictureRadius = 8;

constexpr uint32_t kPalette[]      = { 0x171717, 0xed3838, 0xff812d, 0xffdc00, 0x26b653, 0x00b9aa, 0x2477ed, 0x9551ed, 0xff54a7, 0xffffff };
constexpr uint32_t kHighlighters[] = { 0xffdc00, 0xff912f, 0xff7161, 0xff72b9, 0xc491ff, 0x58baff, 0x4cdeef, 0x50e887, 0xffffff, 0x171717 };
constexpr int      kWidths[] = { 1, 2, 3, 4, 6, 8, 12, 16, 24 }, kFontSizes[] = { 10, 12, 13, 14, 16, 18, 20, 24, 30, 32, 36, 48, 60, 72, 96, 144 };
constexpr std::pair<int, std::string_view> kOpacities[] = { { 20, "Faint" }, { 40, "Light" }, { 60, "Medium" }, { 80, "Strong" }, { 100, "Full" } };
constexpr std::string_view                 kShapes[]    = { "Rectangle", "Rounded", "Ellipse" };
constexpr std::string_view                 kMasks[]     = { "Pixelate", "Blur (secure)", "Blur (smooth)", "Black Out" };
constexpr std::string_view                 kMaskSymbols[] = { "mosaic.fill", "lock.fill", "drop.fill", "rectangle.fill" };
constexpr std::string_view                 kLetterings[]  = { "Standard", "Rounded", "Outlined", "Mono", "Label", "Mono label", "Pill" };
constexpr std::string_view                 kOptions[]     = { "Color", "Width", "Shape", "Redaction", "Opacity", "Font Size", "Text Style", "Background" };

template <class E> constexpr size_t index(E e) { return static_cast<size_t>(std::to_underlying(e)); }

// --- What each tool can be set to -------------------------------------------------------------------------------

std::span<const Option> options_of(Tool t, const Style & s) {
    using enum Option;
    static constexpr Option line[] = { color, width }, form[] = { color, width, shape }, light[] = { color, opacity }, beam[] = { shape }, hide[] = { mask };
    static constexpr Option text[] = { color, font, lettering, background };
    switch (t) {
        case Tool::pen:
        case Tool::line:
        case Tool::arrow:
        case Tool::step: return line;
        case Tool::shape: return form;
        case Tool::highlight: return light;
        case Tool::spotlight: return beam;
        case Tool::redact: return hide;
        case Tool::text: return std::span(text).first(has_background(s.lettering) ? 4 : 3);
        case Tool::select:
        case Tool::crop: return {};
    }
    return {};
}
bool has_slider(Tool t, const Style & s) { return t == Tool::spotlight || (t == Tool::redact && s.mask != Mask::black); }
bool has_switch(Tool t) { return t == Tool::shape || t == Tool::arrow; }  // Filled shapes, and arrows with a comment.

constexpr float sample_width(Option o) { return o == Option::font ? 0 : o == Option::lettering ? 28 : o == Option::width || o == Option::opacity || o == Option::background ? 24 : 18; }
constexpr float sample_inset(Option o) { return o == Option::color ? 5 : 8; }
float           option_width(Option o) {
    const float text = o == Option::width ? 6 + glass::width("24 px", kClock) : o == Option::font ? 2 + glass::width("144 px", kClock) : 0;
    return sample_inset(o) + sample_width(o) + text + 22;
}
float chip_width(std::string_view label) { return glass::width(label) + 28; }
float number_width(Tool t) { return glass::width(t == Tool::spotlight ? "95%" : "100", kClock); }
float options_width(Tool t, const Style & s) {
    if (t == Tool::crop) return chip_width("Reset") + 2 + chip_width("Done");
    float w = 0;
    for (const Option o : options_of(t, s)) w += option_width(o) + 2;
    if (has_slider(t, s)) w += kSlider + number_width(t) + 18;
    if (has_switch(t)) w += kButton + 2;
    return std::max(w - 2, 0.f);
}

// --- Samples of a setting ---------------------------------------------------------------------------------------

Rect around(Point p, float w, float h) { return { p.x - w / 2, p.y - h / 2, w, h }; }

void swatch(Canvas & c, Point p, uint32_t color, float side, bool chosen, bool dark) {
    const Rect r = around(p, side, side);
    if (chosen) c.border(r.inset(-3), { ink(dark, kInk), 1.5f }, side / 2 + 3);
    c.box(r, rgb(color), { ink(dark, 0.24f), 0.5f }, side / 2);
}
void shape_icon(Canvas & c, Rect r, Shape shape, bool filled, Color color) {
    const float radius = shape == Shape::rounded ? 4 : 0;
    if (shape != Shape::ellipse) return filled ? c.fill(r, color, radius) : c.border(r, { color, 1.5f }, radius);
    Path p;
    p.ellipse(filled ? r : r.inset(0.75f));
    filled ? c.fill(p, color) : c.stroke(p, color, { .width = 1.5f });
}
void letters(Canvas & c, Rect r, uint32_t base, uint32_t color, int percent) {
    uint32_t fill = 0;
    for (const int shift : { 16, 8, 0 }) {
        const int from = base >> shift & 255, to = color >> shift & 255;
        fill |= static_cast<uint32_t>(from + (to - from) * percent / 100) << shift;
    }
    c.fill(r, rgb(fill), 5);
    c.text(r, "Aa", glass::kHead, rgb(contrast(fill)), Align::center);
}
void sample(Canvas & c, Option o, Point p, const Style & s, bool dark) {
    const Color color = ink(dark, kInk);
    switch (o) {
        case Option::color: return swatch(c, p, s.color, 18, false, dark);
        case Option::shape: return shape_icon(c, around(p, 16, 12), s.shape, s.filled, color);
        case Option::mask: return glass::symbol(c, around(p, 24, 24), kMaskSymbols[index(s.mask)], 12.5f, color);
        case Option::opacity: return letters(c, around(p, 24, 18), s.color == 0xffffff ? 0x3a3a3a : 0xffffff, s.color, s.opacity);
        case Option::background: return letters(c, around(p, 24, 18), 0x404040, s.color, s.background);
        case Option::font: return;
        case Option::width: {
            const float h = std::max(static_cast<float>(s.size) * 0.75f, 1.f);
            return c.fill(around(p, 24, h), color, h / 2);
        }
        case Option::lettering: {
            Mark m{ .tool = Tool::text, .points = { {} }, .style = s, .text = "Aa" };
            m.style.size = 11;
            m.points[0]  = { p.x - text_width(m.text, font_of(m.style, 1)) / 2, p.y - 11 * 1.25f / 2 };
            const bool black = 30 * (s.color >> 16) + 59 * (s.color >> 8 & 255) + 11 * (s.color & 255) < 5000;
            if (!has_background(s.lettering)) c.fill(around(p, 28, 20), black ? kWhite : kBlack, 5);
            return Painter::draw_mark(c, m, 1, 0, {});
        }
    }
}

// --- Parts of the popovers --------------------------------------------------------------------------------------

struct Row {
    std::string_view symbol;
    std::string      label;
    std::string_view hint    = {};
    bool             enabled = true, opens = false;  // `opens` another popover.
    Fn<void()>       run     = [] {};
};
bool draw_row(Ui & ui, Rect r, const Row & row, bool on = false, const Font & font = kLead) {
    const auto  s    = ui.scope(row.label);
    const bool  dark = ui.theme().dark;
    const float a    = row.enabled ? 1 : kInk3;
    const bool  hit  = glass::control(ui, r, row.label, { .on = on, .enabled = row.enabled, .radius = glass::kRowRadius, .dark = dark }).clicked;
    Canvas &    c    = ui.canvas();
    glass::symbol(c, { r.x + 8, r.y, 20, r.h }, row.symbol, 12.5f, ink(dark, 0.88f * a));
    c.text({ r.x + 34, r.y, r.w - 44 - (row.hint.empty() && !row.opens ? 0.f : 44.f), r.h }, row.label, font, ink(dark, kInk * a));
    if (row.opens) glass::symbol(c, { r.right() - 23, r.y, 20, r.h }, "chevron.right", 10, ink(dark, kInk2 * a));
    c.text({ r.right() - 54, r.y, 44, r.h }, row.hint, kLead, ink(dark, 0.5f * a), Align::right);
    return hit;
}
// Rows that scroll if there is no room for all of them.
void each_row(Ui & ui, Rect area, size_t count, const Fn<void(size_t, Rect)> & draw) {
    ui.scroll_area(area, [&](Rect in) {
        for (size_t i = 0; i < count; ++i) {
            const auto s = ui.scope(i);
            const Rect r{ in.x, in.y + static_cast<float>(i) * kButton, in.w, kButton };
            if (r.touches(area)) draw(i, r);
        }
        return static_cast<float>(count) * kButton;
    });
}
FieldOptions field_on_glass(std::string_view hint, bool dark) { return { .placeholder = hint, .font = kLead, .boxed = false, .focus = true, .color = ink(dark, kInk) }; }
// A popover hangs from the toolbar, `x` in from the left if there is room.
Rect hang(Size window, float x, float w, float h) {
    return { std::round(std::clamp(x, 6.f, std::max(window.w - w - 6, 6.f))), kPopTop, w, std::min(h, window.h - kPopTop - 6) };
}
bool chip(Ui & ui, Rect r, std::string_view label, const glass::ControlOptions & o) {
    const auto           s = ui.scope(label);
    const glass::Control k = glass::control(ui, r, label, o);
    ui.canvas().text(k.rect, label, kBody, k.ink, Align::center);
    return k.clicked;
}
std::string title_of(const Mark & m, size_t number) {
    const bool        shape = m.tool == Tool::shape || m.tool == Tool::spotlight;
    const std::string more  = m.tool == Tool::step     ? std::format("#{}", m.number)
                              : m.tool == Tool::redact ? std::string(kMasks[index(m.style.mask)])
                              : shape                  ? std::string(kShapes[index(m.style.shape)])
                                                       : m.text;
    return std::format("{}. {}{}{}", number, info(m.tool).name, more.empty() ? "" : " · ", more);
}
void check(Canvas & c, Rect row, bool dark) { glass::symbol(c, { row.right() - 25, row.y, 20, row.h }, "checkmark", 11, ink(dark, kInk), Weight::semibold); }

struct Choice {
    Style       style;
    std::string label;
    int         percent = 0;
};
std::vector<Choice> choices_of(Option o, Tool t, const Style & now) {
    std::vector<Choice> all;
    const auto          add = [&](auto Style::* member, auto value, std::string label, int percent = 0) {
        all.push_back({ now, std::move(label), percent });
        all.back().style.*member = value;
    };
    const auto add_names = [&]<class E>(E Style::* member, std::span<const std::string_view> names) {
        for (size_t i = 0; i < names.size(); ++i) add(member, static_cast<E>(i), std::string(names[i]));
    };
    const auto add_sizes = [&](std::span<const int> sizes) {
        for (const int size : sizes) add(&Style::size, size, std::format("{} px", size));
    };
    const auto add_percents = [&](int Style::* member) {
        for (const auto & [percent, name] : kOpacities) add(member, percent, std::string(name), percent);
    };
    switch (o) {
        case Option::color:
            for (const uint32_t color : t == Tool::highlight ? kHighlighters : kPalette) add(&Style::color, color, std::format("#{:06X}", color));
            break;
        case Option::width: add_sizes(kWidths); break;
        case Option::font: add_sizes(kFontSizes); break;
        case Option::shape: add_names(&Style::shape, kShapes); break;
        case Option::mask: add_names(&Style::mask, kMasks); break;
        case Option::lettering: add_names(&Style::lettering, kLetterings); break;
        case Option::opacity: add_percents(&Style::opacity); break;
        case Option::background: add_percents(&Style::background); break;
    }
    return all;
}
bool is_jpeg(const std::string & path) { return extension(path) == "jpg" || extension(path) == "jpeg"; }

}  // namespace

// --- Where everything is ----------------------------------------------------------------------------------------

struct Editor::Layout {
    Rect  tools, options, history, actions, copy;  // Empty if there is no room.
    bool  compact = false;                         // The buttons at the right are symbols only.
    Rect  sheet, picture, part;                    // The picture with its backdrop, without it, and the part that shows, in pixels.
    float fit = 1;                                 // Points for each pixel.

    [[nodiscard]] Point in_window(Point p) const { return { picture.x + (p.x - part.x) * fit, picture.y + (p.y - part.y) * fit }; }
    [[nodiscard]] Rect  in_window(Rect r) const {
        const Point p = in_window(Point{ r.x, r.y });
        return { p.x, p.y, r.w * fit, r.h * fit };
    }
    [[nodiscard]] bool on_toolbar(Point p) const { return std::ranges::any_of(std::array{ tools, options, history, actions, copy }, [p](Rect r) { return r.contains(p); }); }
};

Editor::Layout Editor::layout(Size window) const {
    Layout      l;
    const auto  plate = [](int buttons) { return static_cast<float>(buttons) * kButton + 2 * kEdge; };
    const float copy = glass::width("Copied", kStrong) + 51, widest = options_width(Tool::text, { .lettering = Lettering::pill }) + 2 * kEdge;
    Rect        bar{ kPad, kPad, window.w - 2 * kPad, kBar };
    l.tools = bar.cut_left(plate(static_cast<int>(std::size(kTools))));
    bar.cut_left(kGap);
    // The buttons stay in their places when the user selects a tool with more options.
    const float room = bar.w - widest - kGap, actions = plate(3) + kGap + copy;
    const bool  history = room >= actions + plate(2) + kGap;
    l.compact = !history && room < actions;
    l.copy    = bar.cut_right(l.compact ? kBar : copy), bar.cut_right(kGap);
    l.actions = bar.cut_right(plate(l.compact ? 2 : 3)), bar.cut_right(kGap);
    if (history) l.history = bar.cut_right(plate(2)), bar.cut_right(kGap);
    if (const float w = options_width(drawing_.styled_tool(), drawing_.style()); w > 0 && bar.w > 48) l.options = bar.cut_left(w + 2 * kEdge);

    const bool  crop   = drawing_.tool == Tool::crop;
    const float edge   = kPad + (crop ? kCropPad : 0), top = kPicture + (crop ? kCropPad : 0);
    l.part             = crop ? Rect{ 0, 0, drawing_.size.w, drawing_.size.h } : drawing_.area();
    const float margin = crop ? 0 : Painter::margin(drawing_.now(), l.part);
    const Rect  free{ edge, top, std::max(window.w - 2 * edge, 1.f), std::max(window.h - top - edge, 1.f) };
    const Size  full{ l.part.w + 2 * margin, l.part.h + 2 * margin };
    l.fit     = std::min(free.w / full.w, free.h / full.h) * zoom_;
    l.sheet   = free.centered({ std::round(full.w * l.fit), std::round(full.h * l.fit) });
    l.sheet   = { std::round(l.sheet.x), std::round(l.sheet.y), l.sheet.w, l.sheet.h };
    l.picture = l.sheet.inset(margin * l.fit);
    return l;
}

Editor::Editor(SettingsStore & settings, std::string path, const Image & picture, float scale, bool window)
    : choose_path([](std::string name) { return choose_save_path({ .name = std::move(name), .types = { "png", "jpg", "jpeg" } }); }), path_(std::move(path)), drawing_(picture.pixels(), scale),
      painter_(picture, scale) {
    if (!window) return;
    window_ = std::make_unique<Window>(
        WindowOptions{ .title = file_name(path_), .size = { 960, 640 }, .min_size = { 588, 380 }, .frameless = true, .clear = true, .draggable = true }, [this](Ui & ui) { draw(ui); });
    theme_  = follow_theme(settings, [this](const Theme & t) { window_->set_theme(t); });
    closed_ = window_->closed.connect([this] { closed(); });
    show();
}
void Editor::show() {
    if (window_) window_->show();
}

// --- The view ---------------------------------------------------------------------------------------------------

void Editor::draw(Ui & ui) {
    const Layout l    = layout(ui.size());
    const bool   dark = ui.theme().dark;
    Canvas &     c    = ui.canvas();
    // A press beside a popover closes it and then does its work. A press beside a text only ends the text.
    if (ui.handling() && ui.event().kind == Event::Kind::down && (typing_ || popup_ != Popup::none) && !front_.contains(ui.pointer()) && !l.on_toolbar(ui.pointer())) {
        if (typing_) ui.take_event();
        finish(true);
    }
    {
        const auto window = c.clip(ui.bounds(), kWindowRadius);  // A picture that is zoomed in ends at the edge.
        c.fill(ui.bounds(), rgb(dark ? 0x1c1c1e : 0xf3f3f6));
        picture(ui, l);
    }
    c.border(ui.bounds(), { dark ? gray(255, 0.14f) : gray(0, 0.10f), 0.5f }, kWindowRadius);
    if (typing_) text_field(ui, l);
    toolbar(ui, l);
    popover(ui, l);
    keys(ui);
    if (ui.handling() && !typing_ && popup_ != Popup::comment && popup_ != Popup::send) ui.focus_none();
}

void Editor::picture(Ui & ui, const Layout & l) {
    const State & now  = drawing_.now();
    const bool    dark = ui.theme().dark, crop = drawing_.tool == Tool::crop;
    // The comments of the arrows. Their pins are above the picture, so they get the pointer first.
    const auto each_pin = [&](const Fn<void(int, const Mark &, Point)> & f) {
        for (int i = 0; i < std::ssize(now.marks); ++i)
            if (const Mark & m = *now.marks[static_cast<size_t>(i)]; m.tool == Tool::arrow && !m.text.empty() && (popup_ != Popup::comment || now.selected != i)) f(i, m, l.in_window(m.points[0]));
    };
    int pressed = -1;
    each_pin([&](int i, const Mark & m, Point p) {
        const auto s = ui.scope(static_cast<uint64_t>(i));
        if (ui.touch(around(p, kButton, kButton), { .label = m.text, .cursor = Cursor::hand }).clicked) pressed = i;
    });
    const Cursor cursor = popup_ != Popup::none || drawing_.tool == Tool::select ? Cursor::arrow : drawing_.tool == Tool::text ? Cursor::text : Cursor::cross;
    pointer(ui, l, ui.touch(l.sheet.inset(crop ? -12.f : -4.f), { .label = "Screenshot", .role = "image", .cursor = cursor }));
    if (pressed >= 0) edit_comment(pressed);
    if (!ui.drawing()) return;

    Canvas & c = ui.canvas();
    {
        const auto well  = c.clip(l.sheet, kPictureRadius);
        State      shown = now;
        if (crop) shown.backdrop = 0;
        c.fill(l.sheet, rgb(dark ? 0x2a2a2c : 0xe6e6e8));  // For a transparent picture. A translucent fill of this size takes 6 ms.
        painter_.draw(c, shown, l.part, l.picture, drawing_.draft() ? &*drawing_.draft() : nullptr, typing_ ? typing_->mark : -1);
        selection(c, l);
    }
    c.border(l.sheet, { ink(dark, 0.16f), 0.5f }, kPictureRadius);
    if (crop) crop_frame(c, l);
    each_pin([&](int, const Mark & m, Point p) {
        c.box(around(p, 12, 12), kWhite, { kClear, 0 }, 6, { gray(0, 0.46f), 10, 0 });
        c.fill(around(p, 8, 8), rgb(m.style.color), 4);
    });
}

void Editor::pointer(Ui & ui, const Layout & l, const Touch & t) {
    if (!ui.handling()) return;
    const Point p{ std::clamp(l.part.x + (ui.pointer().x - l.picture.x) / l.fit, 0.f, drawing_.size.w), std::clamp(l.part.y + (ui.pointer().y - l.picture.y) / l.fit, 0.f, drawing_.size.h) };
    if (ui.event().kind == Event::Kind::down && t.press) {
        if (drawing_.tool == Tool::text) return edit_text(p, -1);
        drawing_.press(p, l.fit);
        if (const Mark * const m = drawing_.selected(); t.double_clicked && drawing_.tool == Tool::select && m && m->tool == Tool::text) edit_text(m->points[0], drawing_.now().selected);
    }
    if (t.dragging) drawing_.drag(p);  // Also at the end of the movement.
    if (t.clicked || t.dropped)
        if (const int made = drawing_.release(); made >= 0 && drawing_.tool == Tool::arrow && comments_) edit_comment(made);
}

void Editor::selection(Canvas & c, const Layout & l) const {
    const Mark * const m = drawing_.selected();
    if (!m || typing_) return;
    const Border blue{ glass::kBlue, 1.5f };
    const Rect   r = l.in_window(bounds(*m, drawing_.scale));
    if (m->tool == Tool::shape || m->tool == Tool::redact || m->tool == Tool::spotlight) {
        if (m->tool == Tool::redact) c.border(r.inset(-0.75f), blue);
        if (m->tool == Tool::spotlight) {
            Path p;
            add_shape(p, m->style.shape, r, drawing_.scale * l.fit);
            c.stroke(p, blue.color, { .width = blue.width });
        }
        for (const Point p : { Point{ r.x, r.y }, { r.right(), r.y }, { r.right(), r.bottom() }, { r.x, r.bottom() } }) glass::handle(c, p);
    } else if (drawing_.tool == Tool::select) {
        if (m->tool != Tool::line && m->tool != Tool::arrow) return c.border(r.inset(-6), blue, 5);
        for (const Point p : { m->points.front(), m->points.back() }) glass::handle(c, l.in_window(p));
    }
}

void Editor::crop_frame(Canvas & c, const Layout & l) const {
    const Rect r = l.in_window(drawing_.area());
    {
        Path outside;
        outside.rect(l.sheet, kPictureRadius).rect(r);
        c.fill(outside, gray(0, 0.55f), true);
    }
    for (const float third : { 1 / 3.f, 2 / 3.f }) {
        c.fill({ r.x + r.w * third, r.y, 0.5f, r.h }, gray(255, 0.34f));
        c.fill({ r.x, r.y + r.h * third, r.w, 0.5f }, gray(255, 0.34f));
    }
    // One shape has one shadow. All of it is outside of the pixels that stay.
    const float least = std::min(r.w, r.h) * 0.3f, arm = std::min(least, 20.f) + 3, bar = std::min(least, 24.f), w = 3;
    Path        frame;
    frame.rect({ r.x - 1, r.y - 1, r.w + 2, 1 }).rect({ r.x - 1, r.bottom(), r.w + 2, 1 }).rect({ r.x - 1, r.y, 1, r.h }).rect({ r.right(), r.y, 1, r.h });
    for (const float x : { r.x - w, r.right() + w - arm })
        for (const float y : { r.y - w, r.bottom() }) frame.rect({ x, y, arm, w });
    for (const float x : { r.x - w, r.right() })
        for (const float y : { r.y - w, r.bottom() + w - arm }) frame.rect({ x, y, w, arm });
    for (const float y : { r.y - w, r.bottom() }) frame.rect({ r.center().x - bar / 2, y, bar, w });
    for (const float x : { r.x - w, r.right() }) frame.rect({ x, r.center().y - bar / 2, w, bar });
    const auto shadow = c.shadow({ gray(0, 0.55f), 2 });
    c.fill(frame, kWhite);
}

void Editor::text_field(Ui & ui, const Layout & l) {
    constexpr std::string_view kHint = "Type…";
    const Style & s    = drawing_.style();
    const Font    font = font_of(s, drawing_.scale * l.fit);
    const Point   p    = l.in_window(typing_->at);
    front_ = { p.x, p.y, std::max(text_width(typing_->text.empty() ? kHint : typing_->text, font) + font.size + 16, 96.f), font.size * 1.25f };
    ui.overlay(front_, [&] {
        const FieldResult f = ui.text_field(front_, typing_->text, { .placeholder = kHint, .font = font, .boxed = false, .focus = true, .select = typing_->mark >= 0, .color = rgb(s.color) });
        if (f.submitted || f.cancelled) finish(f.submitted);
    });
}

// --- The toolbar ------------------------------------------------------------------------------------------------

void Editor::toolbar(Ui & ui, const Layout & l) {
    const bool  dark = ui.theme().dark;
    const Glass plate{ .radius = kBar / 2, .dark = dark, .flat = gray(255, dark ? 0.09f : 0.9f) };
    const auto  button = [&](Rect & row, std::string_view symbol, std::string_view label, glass::ControlOptions o = {}) {
        const auto s = ui.scope(label);
        o.dark       = dark;
        return glass::icon(ui, row.cut_left(kButton), symbol, label, o);
    };
    ui.glass(l.tools, plate, [&] {
        Rect row = l.tools.inset(kEdge);
        // The pill under the tool in use slides to the next one.
        ui.canvas().fill({ row.x + kButton * ui.animate(static_cast<float>(index(drawing_.tool)), 18), row.y, kButton, kButton }, ink(dark, dark ? 0.18f : 0.11f), kButton / 2);
        for (const ToolInfo & t : kTools)
            if (button(row, t.symbol, t.name, { .on = t.tool == drawing_.tool, .bare = t.tool == drawing_.tool })) pick(t.tool);
    });
    if (!l.options.empty()) ui.glass(l.options, plate, [&] { ui.clip(l.options, [&] { options(ui, l); }, kBar / 2); });
    if (!l.history.empty())
        ui.glass(l.history, plate, [&] {
            Rect row = l.history.inset(kEdge);
            if (button(row, "arrow.uturn.backward", "Undo", { .enabled = drawing_.can_undo() || typing_ })) travel(true);
            if (button(row, "arrow.uturn.forward", "Redo", { .enabled = drawing_.can_redo() })) travel(false);
        });
    ui.glass(l.actions, plate, [&] {
        Rect       row  = l.actions.inset(kEdge);
        const bool more = popup_ == Popup::more || popup_ == Popup::marks || popup_ == Popup::backdrop;
        if (!l.compact && button(row, saved_ ? "checkmark" : "square.and.arrow.down", "Save")) save();
        if (button(row, "square.and.arrow.up", "Actions", { .on = popup_ == Popup::send })) open(Popup::send);
        if (button(row, "ellipsis", "More", { .on = more })) more ? finish(true) : open(Popup::more);
    });
    ui.overlay(l.copy, [&] { copy_button(ui, l); });
}

void Editor::copy_button(Ui & ui, const Layout & l) {
    // It steps back during a crop, because "Done" is the next step then.
    const bool             dark = ui.theme().dark, crop = drawing_.tool == Tool::crop;
    const glass::Control   k    = glass::control(ui, l.copy, "Copy", { .fill = crop ? glass::Fill::soft : glass::Fill::solid, .dark = dark });
    const std::string_view label = copied_ ? "Copied" : "Copy", symbol = copied_ ? "checkmark" : "doc.on.doc";
    const Color            color = !copied_ ? k.ink : dark && !crop ? rgb(0x1b8f45) : glass::kGreen;
    Canvas &               c     = ui.canvas();
    if (l.compact) {
        glass::symbol(c, k.rect, symbol, 13, color);
    } else {
        const float w = glass::width(label, kStrong), x = l.copy.x + std::round((l.copy.w - 21 - w) / 2);
        glass::symbol(c, { x - 5, l.copy.y, 24, l.copy.h }, symbol, 12.5f, color, copied_ ? Weight::semibold : Weight::medium);
        c.text({ x + 21, l.copy.y, w + 1, l.copy.h }, label, kStrong, k.ink);
    }
    if (k.clicked) copy();
}

void Editor::options(Ui & ui, const Layout & l) {
    const Tool  tool = drawing_.styled_tool();
    const Style now  = drawing_.style();
    const bool  dark = ui.theme().dark;
    Rect        row  = l.options.inset(kEdge);
    Canvas &    c    = ui.canvas();
    if (tool == Tool::crop) {
        if (chip(ui, row.cut_left(chip_width("Reset")), "Reset", { .enabled = drawing_.now().crop.has_value(), .dark = dark })) drawing_.set_crop({});
        row.cut_left(2);
        if (chip(ui, row.cut_left(chip_width("Done")), "Done", { .fill = glass::Fill::solid, .dark = dark })) pick(Tool::select);
        return;
    }
    for (const Option o : options_of(tool, now)) {
        const auto  s      = ui.scope(index(o));
        const Rect  r      = row.cut_left(option_width(o));
        const bool  off    = o == Option::width && tool == Tool::shape && now.filled;  // A filled shape has no line.
        const float width  = sample_width(o), x = r.x + sample_inset(o);
        const bool  opened = popup_ == Popup::option && option_ == o;
        {
            std::optional<Canvas::Scope> pale;
            if (off) pale.emplace(c.alpha(kInk3));
            if (glass::control(ui, r, kOptions[index(o)], { .on = opened, .enabled = !off, .dark = dark }).clicked) open(Popup::option, o, r.x - kEdge);
            sample(c, o, { x + width / 2, r.center().y }, now, dark);
            if (o == Option::width || o == Option::font) c.text({ x + (width > 0 ? width + 6 : 2), r.y, 60, r.h }, std::format("{} px", now.size), kClock, ink(dark, kInk));
            glass::symbol(c, { r.right() - 20, r.y + 0.5f, 16, r.h }, "chevron.down", 8, ink(dark, 0.5f), Weight::semibold);
        }
        row.cut_left(2);
    }
    if (has_slider(tool, now)) {
        const bool  dims  = tool == Tool::spotlight;
        const float right = number_width(tool);
        const Rect  track{ row.x + 4, row.y, std::clamp(row.w - 4 - right - 16, 64.f, kSlider), row.h };
        const bool  first = ui.handling() && ui.event().kind == Event::Kind::down && ui.hovers(track);  // The complete movement is one step for undo.
        float       value = static_cast<float>(dims ? drawing_.now().dim : now.strength);
        const bool  moved = glass::slider(ui, track, value, dims ? 0.f : 1.f, dims ? 95.f : 100.f, dims ? "Dim" : "Strength", 14, dark);
        const int   whole = static_cast<int>(std::lround(value));
        if (first || moved) {
            Style next    = now;
            next.strength = whole;
            dims ? drawing_.set_dim(whole, first) : drawing_.set_style(next, first);
        }
        c.text({ track.right() + 8, row.y, right + 1, row.h }, std::format("{}{}", whole, dims ? "%" : ""), kClock, ink(dark, kInk), Align::right);
    }
    if (!has_switch(tool)) return;
    const Rect           r    = row.cut_left(kButton);
    const bool           fill = tool == Tool::shape, on = fill ? now.filled : comments_;
    const glass::Control k    = glass::control(ui, r, fill ? "Filled" : "Comment", { .on = on, .tooltip = fill ? "Filled" : "Comment", .dark = dark });
    fill ? shape_icon(c, around(k.rect.center(), 18, 14), now.shape, true, k.ink) : glass::symbol(c, k.rect, "text.bubble", 13.5f, k.ink);
    if (!k.clicked) return;
    Style next  = now;
    next.filled = !now.filled;
    if (fill) drawing_.set_style(next);
    else if (drawing_.selected()) edit_comment(drawing_.now().selected);
    else comments_ = !comments_;
}

// --- The popovers -----------------------------------------------------------------------------------------------

void Editor::sheet(Ui & ui, Rect r, const Fn<void()> & body) {
    front_          = r;
    const bool dark = ui.theme().dark;
    const auto s    = ui.scope(index(popup_) << 8 | index(option_));  // Each popover is a new pane, so it grows.
    ui.glass(r, { .radius = glass::kPopRadius, .dark = dark, .tint = fade(dark ? glass::kSmoke : glass::kPaper, 0.4f), .enter = 0.94f }, body);
}

void Editor::popover(Ui & ui, const Layout & l) {
    switch (popup_) {
        case Popup::none: return;
        case Popup::option: return option_ == Option::color ? colors(ui) : choices(ui);
        case Popup::comment: return comment(ui, l);
        case Popup::more: return more(ui, l);
        case Popup::marks: return marks(ui, l);
        case Popup::backdrop: return backdrops(ui, l);
        case Popup::send: return send(ui);
    }
}

void Editor::colors(Ui & ui) {
    const Style now  = drawing_.style();
    const auto  all  = choices_of(Option::color, drawing_.styled_tool(), now);
    const Rect  r    = hang(ui.size(), popup_x_, 168, 96);
    const bool  dark = ui.theme().dark;
    sheet(ui, r, [&] {
        for (size_t i = 0; i < all.size(); ++i) {
            const auto  s = ui.scope(i);
            const Rect  cell{ r.x + 9 + 30 * static_cast<float>(i % 5), r.y + 9 + 30 * static_cast<float>(i / 5), 30, 30 };
            const Touch t = ui.touch(cell, { .label = all[i].label, .cursor = Cursor::hand });
            swatch(ui.canvas(), cell.center(), all[i].style.color, t.hover ? 21 : 19, all[i].style == now, dark);
            if (t.clicked) choose(all[i].style);
        }
        ui.canvas().text({ r.x, r.bottom() - 25, r.w, 18 }, std::format("#{:06X}", now.color), glass::kBadge, ink(dark, kInk2), Align::center);
    });
}
void Editor::choices(Ui & ui) {
    const Style now  = drawing_.style();
    const auto  all  = choices_of(option_, drawing_.styled_tool(), now);
    const bool  font = option_ == Option::font, dark = ui.theme().dark;
    const Rect  r    = hang(ui.size(), popup_x_, font ? 132 : 200, std::min(static_cast<float>(all.size()), 9.5f) * kButton + 2 * glass::kPopPad);
    sheet(ui, r, [&] {
        each_row(ui, r.inset(glass::kPopPad), all.size(), [&](size_t i, Rect row) {
            Canvas &    c = ui.canvas();
            const float x = row.x + (font ? 10 : 46);
            if (glass::control(ui, row, all[i].label, { .radius = glass::kRowRadius, .dark = dark }).clicked) choose(all[i].style);
            sample(c, option_, { row.x + 23, row.center().y }, all[i].style, dark);
            c.text({ x, row.y, row.right() - 26 - x, row.h }, all[i].label, font || option_ == Option::width ? kClock : kLead, ink(dark, kInk));
            if (all[i].percent) c.text({ x, row.y, row.right() - 28 - x, row.h }, std::format("{}%", all[i].percent), glass::kBadge, ink(dark, kInk2), Align::right);
            if (all[i].style == now) check(c, row, dark);
        });
    });
}
void Editor::choose(const Style & s) {
    popup_ = Popup::none;
    drawing_.set_style(s);
}

void Editor::comment(Ui & ui, const Layout & l) {
    const Mark &   m    = *drawing_.selected();
    const bool     text = !trim(draft_).empty(), more = text || !m.text.empty(), dark = ui.theme().dark;
    const Point    tail = l.in_window(m.points[0]);
    const Size     size = ui.size();
    const float    w = std::min(320.f, size.w - 8), h = more ? 76 : 44, above = tail.y - h - 10, below = tail.y + 10;
    const float    top = above >= l.sheet.y || below + h > size.h - 6 ? above : below;
    const Rect     r{ std::round(std::clamp(tail.x - w / 2, 6.f, std::max(size.w - w - 6, 6.f))), std::round(std::clamp(top, 6.f, std::max(size.h - h - 6, 6.f))), w, h };
    sheet(ui, r, [&] {
        const float       y = r.y + (more ? 40 : 8);
        const FieldResult f = ui.text_field({ r.x + 14, r.y + 8, r.w - (more ? 28 : 58), kButton }, draft_, field_on_glass("Add a comment…", dark));
        const bool        gone = !m.text.empty() && chip(ui, { r.x + 8, y, glass::width("Delete") + 22, kButton }, "Delete", { .dark = dark });
        const auto        fill = text ? glass::Fill::solid : glass::Fill::soft;
        const bool        save = glass::icon(ui, { r.right() - 36, y, kButton, kButton }, "arrow.up", "Save Comment", { .fill = fill, .enabled = more, .dark = dark }, 13);
        if (gone) draft_.clear();
        if (gone || save || f.submitted || f.cancelled) finish(!f.cancelled);
    });
}

void Editor::more(Ui & ui, const Layout & l) {
    const State &    now = drawing_.now();
    std::vector<Row> rows;
    if (l.history.empty()) {
        rows.push_back({ .symbol = "arrow.uturn.backward", .label = "Undo", .hint = "⌘Z", .enabled = drawing_.can_undo(), .run = [this] { travel(true); } });
        rows.push_back({ .symbol = "arrow.uturn.forward", .label = "Redo", .hint = "⇧⌘Z", .enabled = drawing_.can_redo(), .run = [this] { travel(false); } });
    }
    rows.push_back({ .symbol = "list.bullet", .label = std::format("Marks ({})", now.marks.size()), .enabled = !now.marks.empty(), .opens = true, .run = [this] { popup_ = Popup::marks; } });
    rows.push_back({ .symbol = "rectangle.inset.filled", .label = "Backdrop Frame…", .opens = true, .run = [this] { popup_ = Popup::backdrop; } });
    rows.push_back({ .symbol = "trash", .label = "Delete", .hint = "⌫", .enabled = now.selected >= 0, .run = [this] { drawing_.erase(drawing_.now().selected); } });
    rows.push_back({ .symbol = "arrow.counterclockwise", .label = "Reset All", .enabled = !now.marks.empty() || now.crop || now.backdrop, .run = [this] { drawing_.clear(); } });
    const size_t line = rows.size();
    rows.push_back({ .symbol = "square.and.arrow.down", .label = "Save", .hint = "⌘S", .run = [this] { save(); } });
    rows.push_back({ .symbol = "pin", .label = "Pin to Screen", .run = [this] { pin_copy(); } });
    rows.push_back({ .symbol = "folder", .label = "Reveal in Finder", .run = [this] { reveal(path_); } });
    rows.push_back({ .symbol = "xmark", .label = "Close", .hint = "⌘W", .run = [this] { close(); } });

    const float w = 224;
    const Rect  r = hang(ui.size(), l.actions.right() - w, w, static_cast<float>(rows.size()) * kButton + 11 + 2 * glass::kPopPad);
    sheet(ui, r, [&] {
        Rect in = r.inset(glass::kPopPad);
        for (size_t i = 0; i < rows.size(); ++i) {
            if (i == line) ui.canvas().fill({ r.x + 16, in.cut_top(11).y + 5, r.w - 32, 0.5f }, ink(ui.theme().dark, glass::kHair + 0.04f));
            if (!draw_row(ui, in.cut_top(kButton), rows[i])) continue;
            popup_ = Popup::none;
            return rows[i].run();
        }
    });
}
void Editor::marks(Ui & ui, const Layout & l) {
    const auto  all  = drawing_.now().marks;  // A copy, because a row can delete a mark.
    const bool  dark = ui.theme().dark;
    const float w    = std::min(320.f, ui.size().w - 12);
    const Rect  r    = hang(ui.size(), l.actions.right() - w, w, static_cast<float>(std::max(all.size(), 1uz)) * kButton + 2 * glass::kPopPad), in = r.inset(glass::kPopPad);
    sheet(ui, r, [&] {
        if (all.empty()) ui.canvas().text(in, "No marks", kLead, ink(dark, kInk3), Align::center);
        each_row(ui, in, all.size(), [&](size_t row, Rect at) {
            const size_t i  = all.size() - 1 - row;  // The mark in front is the first row.
            const bool   on = drawing_.now().selected == static_cast<int>(i);
            if (glass::icon(ui, at.cut_right(kButton), "trash", "Delete Mark", { .low = true, .radius = glass::kRowRadius, .dark = dark }, 12)) return drawing_.erase(static_cast<int>(i));
            at.cut_right(2);
            if (draw_row(ui, at, { .symbol = info(all[i]->tool).symbol, .label = title_of(*all[i], i + 1) }, on, on ? kBody : kLead)) pick(Tool::select), drawing_.select(static_cast<int>(i));
        });
    });
}
void Editor::backdrops(Ui & ui, const Layout & l) {
    const Rect r = hang(ui.size(), l.actions.right() - 200, 200, static_cast<float>(std::size(kBackdrops)) * kButton + 2 * glass::kPopPad);
    sheet(ui, r, [&] {
        Rect in = r.inset(glass::kPopPad);
        for (int i = 0; const Backdrop & b : kBackdrops) {
            const Rect row = in.cut_top(kButton);
            if (draw_row(ui, row, { .label = std::string(b.name) })) popup_ = Popup::none, drawing_.set_backdrop(i);
            if (i) ui.canvas().fill({ row.x + 9, row.center().y - 6, 18, 12 }, Gradient{ rgb(b.from), rgb(b.to), true }, 3);
            if (drawing_.now().backdrop == i) check(ui.canvas(), row, ui.theme().dark);
            ++i;
        }
    });
}
void Editor::send(Ui & ui) {
    std::vector<Row> rows;
    rows.push_back({ .symbol = "doc.on.doc", .label = "Copy Image", .hint = "⌘C", .run = [this] { copy(); } });
    rows.push_back({ .symbol = "square.and.arrow.down", .label = "Save As…", .hint = "⇧⌘S", .run = [this] { save_as(); } });
    rows.push_back({ .symbol = "pin", .label = "Pin to Screen", .run = [this] { pin_copy(); } });
    rows.push_back({ .symbol = "folder", .label = "Reveal in Finder", .run = [this] { reveal(path_); } });
    std::erase_if(rows, [&](const Row & row) { return find_ascii(row.label, trim(draft_)) == std::string::npos && find_ascii(row.hint, trim(draft_)) == std::string::npos; });

    const bool  dark = ui.theme().dark;
    const float w    = std::min(320.f, ui.size().w - 2 * kPad);
    const Rect  r    = hang(ui.size(), ui.size().w - kPad - w, w, kListRow * static_cast<float>(1 + std::max(rows.size(), 1uz)) + 2 * glass::kPopPad + 5);
    sheet(ui, r, [&] {
        Canvas &          c  = ui.canvas();
        Rect              in = r.inset(glass::kPopPad), search = in.cut_top(kListRow);
        const FieldResult f  = ui.text_field({ search.x + 32, search.y, search.w - 42, search.h }, draft_, field_on_glass("Search actions…", dark));
        glass::symbol(c, { search.x + 8, search.y, 20, search.h }, "magnifyingglass", 12.5f, ink(dark, kInk2));
        c.fill({ r.x + 16, in.cut_top(5).y + 2.5f, r.w - 32, 0.5f }, ink(dark, glass::kHair + 0.04f));
        if (rows.empty()) c.text(in, "No results", kLead, ink(dark, kInk3), Align::center);
        if (f.changed) chosen_ = 0;
        if (f.cancelled) return finish(false);
        if (rows.empty()) return;
        if (ui.key(key::down)) chosen_ = (chosen_ + 1) % rows.size();
        if (ui.key(key::up)) chosen_ = (chosen_ + rows.size() - 1) % rows.size();
        for (size_t i = 0; i < rows.size(); ++i)
            if (draw_row(ui, in.cut_top(kListRow), rows[i], i == chosen_, kBody) || (f.submitted && i == chosen_)) return finish(false), rows[i].run();
    });
}

// --- What the user does -----------------------------------------------------------------------------------------

void Editor::keys(Ui & ui) {
    if (!ui.handling() || ui.event().kind != Event::Kind::key) return;
    constexpr Mods shift = mod::left_cmd | mod::left_shift;
    if (ui.command(key::z)) travel(true);
    if (ui.key(key::z, shift)) travel(false);
    if (ui.command(key::s)) save();
    if (ui.key(key::s, shift)) save_as();
    if (ui.command(key::c)) copy();
    if (ui.command(key::w)) return close();
    if (ui.command(key::digits[0])) zoom_ = 1;
    if (const std::string_view text = ui.event().text; ui.event().mods & mod::cmd && (text == "+" || text == "=" || text == "-")) {
        zoom_ = std::clamp(zoom_ * (text == "-" ? 0.8f : 1.25f), 0.5f, 4.f);
        ui.take_event();
    }
    if (ui.key(key::escape)) {
        if (typing_ || popup_ != Popup::none) finish(false);
        else if (drawing_.selected()) drawing_.select(-1);
        else if (drawing_.tool == Tool::crop) pick(Tool::select);
        else return close();
    }
    if (drawing_.tool == Tool::crop && ui.key(key::enter)) pick(Tool::select);
    if (ui.key(key::backspace) || ui.key(key::forward_delete)) finish(true), drawing_.erase(drawing_.now().selected);
    if (const std::string letter = lower_ascii(ui.typed()); letter.size() == 1)
        if (const auto * const t = std::ranges::find(kTools, letter[0], &ToolInfo::key); t != std::end(kTools)) pick(t->tool);
}

void Editor::open(Popup p, Option o, float x) {
    const bool same = popup_ == p && option_ == o;
    finish(true);
    if (!same) popup_ = p, option_ = o, popup_x_ = x, chosen_ = 0, draft_.clear();
}
void Editor::finish(bool keep) {
    const Popup popup = std::exchange(popup_, Popup::none);
    if (const auto typed = std::exchange(typing_, {})) {
        const std::string_view text = trim(typed->text);
        if (!keep || text.empty()) return;
        if (typed->mark >= 0) drawing_.set_text(typed->mark, std::string(text));
        else drawing_.add({ .tool = Tool::text, .points = { typed->at }, .style = drawing_.style(), .text = std::string(text) });
    } else if (popup == Popup::comment && keep) {
        drawing_.set_text(drawing_.now().selected, std::string(trim(draft_)));
    }
}
void Editor::edit_text(Point at, int mark) {
    finish(true);
    typing_ = Typing{ mark < 0 ? "" : drawing_.now().marks[static_cast<size_t>(mark)]->text, at, mark };
}
void Editor::edit_comment(int mark) {
    finish(true);
    drawing_.select(mark);
    popup_ = Popup::comment;
    draft_ = drawing_.selected()->text;
}
void Editor::pick(Tool t) {
    finish(true);
    drawing_.pick(t);
}
void Editor::travel(bool back) {
    const bool typed = typing_.has_value();
    finish(false);
    if (typed && back) return;  // The first undo only ends the text.
    back ? drawing_.undo() : drawing_.redo();
}

// --- What happens to the picture --------------------------------------------------------------------------------

void Editor::copy() {
    finish(true);
    const auto png = encode({ painter_.flatten(drawing_.now()), drawing_.scale }, ImageFormat::png);
    if (png && clipboard::copy_image({ reinterpret_cast<const uint8_t *>(png->data()), png->size() })) show_done(copied_);
}
bool Editor::write(const std::string & path) {
    const auto data = encode({ painter_.flatten(drawing_.now()), drawing_.scale }, is_jpeg(path) ? ImageFormat::jpeg : ImageFormat::png);
    return data && write_file(path, *data);
}
void Editor::save() {
    finish(true);
    // The editor opens other formats too, but it writes only PNG and JPEG.
    if ((extension(path_) != "png" && !is_jpeg(path_)) || !write(path_)) return save_as();
    show_done(saved_);
    saved();
}
void Editor::save_as() {
    finish(true);
    // The panel has its own event loop, so it opens after this event.
    on_main([this, alive = alive_.weak()] {
        if (alive.expired()) return;
        const std::string path = choose_path(file_name(path_));
        if (alive.expired() || path.empty() || !write(path)) return;
        path_ = path;
        if (window_) window_->set_title(file_name(path_));
        saved();
    });
}
void Editor::pin_copy() {
    finish(true);
    std::random_device random;
    const std::string  path = std::format("{}/cex-pin-{:08x}{:08x}.png", environment("TMPDIR", "/tmp"), random(), random());
    if (write(path)) pin(path);
}
void Editor::show_done(bool & which) {
    copied_ = saved_ = false;
    which   = true;
    done_   = Timer::once(1400ms, [this] {
        copied_ = saved_ = false;
        if (window_) window_->redraw();
    });
    if (window_) window_->redraw();
}

}  // namespace cex::shot
