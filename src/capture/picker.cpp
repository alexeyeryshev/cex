#include "picker.hpp"

#include "../base/text.hpp"
#include "../ui/glass.hpp"

#include <CoreGraphics/CoreGraphics.h>
#include <ranges>

namespace cex {

using namespace ui;

namespace {

constexpr float kVeil = 0.34f, kMargin = 8, kLoupe = 104, kLoupePixel = 4, kMinRecording = 36;
struct Tab {
    CaptureMode      mode;
    std::string_view title, symbol;
};
constexpr Tab kModes[] = {
    { CaptureMode::area, "Area", "rectangle.dashed" }, { CaptureMode::window, "Window", "macwindow" },       { CaptureMode::screen, "Screen", "display" },
    { CaptureMode::record, "Record", "record.circle" }, { CaptureMode::text, "Text", "text.viewfinder" },
};
constexpr std::string_view kHint = "Drag to record an area   ·   Space for full screen   ·   Esc to cancel";

float       mode_width(std::string_view title) { return 32 + glass::width(title) + 14; }
std::string size_text(Size s) { return std::format("{:.0f} × {:.0f}", std::max(s.w, 1.f), std::max(s.h, 1.f)); }

// Fills `all` without the `hole`. Each step of a drag draws this. A path also costs the area of its hole, and this can be most of a large screen.
void around(Canvas & c, Rect hole, Rect all, Color color) {
    c.fill({ all.x, all.y, all.w, hole.y - all.y }, color);
    c.fill({ all.x, hole.bottom(), all.w, all.bottom() - hole.bottom() }, color);
    c.fill({ all.x, hole.y, hole.x - all.x, hole.h }, color);
    c.fill({ hole.right(), hole.y, all.right() - hole.right(), hole.h }, color);
}
// The first thing on the clear overlay.
void veil(Canvas & c, Rect all, Rect hole, float radius) {
    if (!c.cg()) return;
    const Color dark  = gray(0, kVeil);
    const auto  state = c.clip(all);
    CGContextSetBlendMode(c.cg(), kCGBlendModeCopy);  // To mix the color with the pixels below needs 20 ms on a 5K screen, and nothing is there.
    if (hole.empty()) return c.fill(all, dark);
    if (radius > 0) return c.fill(Path().rect(all).rect(hole, radius), dark, true);
    // On whole pixels, no line shows between the parts. The second ring is the rest of a pixel at the hole.
    const float px = c.scale(), x = std::floor(hole.x * px) / px, y = std::floor(hole.y * px) / px;
    const Rect  box{ x, y, std::ceil(hole.right() * px) / px - x, std::ceil(hole.bottom() * px) / px - y };
    around(c, box, all, dark);
    around(c, hole, box, dark);
}

// The line around the selection is white with a dark edge, so it shows on each picture. It is outside of the selected pixels.
void outline(Canvas & c, Rect r, float radius) {
    const float hair = 1 / std::max(c.scale(), 1.f);
    if (radius > 0) {
        c.border(r.inset(-2 - hair), { gray(0, 0.30f), hair }, radius + 2 + hair);
        c.border(r.inset(-2), { gray(255, 0.96f), 2.5f }, radius + 2);
        return;
    }
    around(c, r.inset(-1), r.inset(-1 - hair), gray(0, 0.32f));
    around(c, r, r.inset(-1), gray(255, 0.96f));
    const float arm = std::min(12.f, std::min(r.w, r.h) * 0.4f), w = 2.5f;
    if (arm < 4) return;
    for (const bool right : { false, true })
        for (const bool low : { false, true }) {
            c.fill({ right ? r.right() - arm : r.x - w, low ? r.bottom() : r.y - w, arm + w, w }, kWhite);
            c.fill({ right ? r.right() : r.x - w, low ? r.bottom() - arm : r.y - w, w, arm + w }, kWhite);
        }
}

// A crosshair with a sign for the mode: a red light for a recording, and a small tag for text.
Rect crosshair(Canvas & c, CaptureMode mode, Point p, Size screen) {
    const float hair = 1 / std::max(c.scale(), 1.f), arm = mode == CaptureMode::area ? 10.f : 9.f, halo = mode == CaptureMode::text ? 0.75f : 0.5f;
    // On whole pixels, so that the lines stay sharp while they move.
    const auto  snap = [hair](float v) { return std::floor(v / hair + 0.001f) * hair + std::max(0.f, 2 * hair - 1) / 2; };
    const float x = snap(p.x), y = snap(p.y);
    const auto  disc = [&](float cx, float cy, float d, Color color) { c.fill({ cx - d / 2, cy - d / 2, d, d }, color, d / 2); };
    const auto  arms = [&](float grow, Color color) {
        c.fill({ x - arm - grow, y - 0.5f - grow, 2 * (arm + grow), 1 + 2 * grow }, color);
        c.fill({ x - 0.5f - grow, y - arm - grow, 1 + 2 * grow, 2 * (arm + grow) }, color);
    };
    const float side = p.x + 10.25f > screen.w ? -7.f : 7.f, down = p.y + 10.25f > screen.h ? -7.f : 7.f;
    const Rect  all{ x - 40, y - 40, 80, 80 };
    disc(x, y, 7 + 2 * hair, gray(255, halo));
    disc(x, y, 7, gray(0, 0.3f));
    if (c.cg()) {
        const auto here  = c.clip(all);
        const auto group = c.alpha(halo);  // The parts of the halo do not add up. Without the clip, this layer is as large as the screen.
        arms(hair, kWhite);
        if (mode == CaptureMode::record) disc(x + side, y + down, 4.5f + 2 * hair, kWhite);
    }
    arms(0, kBlack);
    if (mode == CaptureMode::record) disc(x + side, y + down, 4.5f, glass::kRed);
    if (mode == CaptureMode::text) {
        const Rect tag{ p.x + 27 > screen.w - kMargin ? x - 27 : x + 5, p.y + 21 > screen.h - kMargin ? y - 21 : y + 5, 22, 16 };
        glass::plate(c, tag, 5);
        glass::symbol(c, tag, "textformat", 9.5f, gray(255, glass::kInk), Weight::semibold);
    }
    return all;
}

// The pixels around the pointer, large enough to count. A box marks the pixel under the pointer.
void loupe(Canvas & c, const Image & shot, Point p, Size screen, Rect at) {
    if (!c.shows(at.inset(-14))) return;
    constexpr float kCells = 27;
    const Size  pixels = shot.pixels();
    const float hair = 1 / c.scale(), k = pixels.w / screen.w;
    const Point middle = at.center(), pixel{ std::clamp(std::floor(p.x * k), 0.f, pixels.w - 1), std::clamp(std::floor(p.y * k), 0.f, pixels.h - 1) };
    const Point corner{ middle.x - kCells * kLoupePixel / 2, middle.y - kCells * kLoupePixel / 2 };
    c.box(at, rgb(0x17171b), { kClear, 0 }, kLoupe / 2, { gray(0, 0.42f), 14, 4 });
    {
        const auto round = c.clip(at, kLoupe / 2);
        // One source pixel is a square of 4 points. The clip hides the rest of the picture.
        const float half = std::floor(kCells / 2);
        c.image({ corner.x - (pixel.x - half) * kLoupePixel, corner.y - (pixel.y - half) * kLoupePixel, pixels.w * kLoupePixel, pixels.h * kLoupePixel }, shot, 0, Fit::pixels);
        for (float i = 1; i < kCells; ++i) {
            c.fill({ corner.x + i * kLoupePixel, at.y, hair, at.h }, gray(255, 0.07f));
            c.fill({ at.x, corner.y + i * kLoupePixel, at.w, hair }, gray(255, 0.07f));
        }
    }
    const Rect box = Rect{ middle.x, middle.y, 0, 0 }.inset(-kLoupePixel / 2);
    c.border({ box.x - 2 * hair - 1, box.y - 2 * hair - 1, box.w + 4 * hair + 2, box.h + 4 * hair + 2 }, { gray(0, 0.55f), 2 * hair }, 1.5f);
    c.border({ box.x - 1 - hair, box.y - 1 - hair, box.w + 2 + 2 * hair, box.h + 2 + 2 * hair }, { kWhite, 1 }, 1);
    c.border(at, { gray(255, 0.92f), 2 }, kLoupe / 2);
    c.border(at.inset(2), { gray(0, 0.30f), hair }, kLoupe / 2 - 2);
}

}  // namespace

Rect selected_area(Point from, Point to, Size screen, bool recording) {
    if (!std::isfinite(from.x + from.y + to.x + to.y + screen.w + screen.h) || screen.w <= 0 || screen.h <= 0) return {};
    const auto axis = [recording](float a, float b, float limit) -> std::pair<float, float> {
        a = std::clamp(a, 0.f, limit), b = std::clamp(b, 0.f, limit);
        const float least = std::min(kMinRecording, limit);
        if (a == b || !recording || std::abs(b - a) >= least) return { std::min(a, b), std::abs(b - a) };
        return { std::clamp(b < a ? a - least : a, 0.f, limit - least), least };  // It grows in the direction of the drag.
    };
    const auto [x, w] = axis(from.x, to.x, screen.w);
    const auto [y, h] = axis(from.y, to.y, screen.h);
    return w > 0 && h > 0 ? Rect{ x, y, w, h } : Rect{};
}

Rect label_frame(Rect target, Size label, Size screen, std::optional<Point> pointer) {
    constexpr float kGap = 14;
    const auto      axis = [&](float from, float length, float size, float limit, std::optional<float> at) {
        float place = from + (length - size) / 2;
        if (at) {
            const float p = std::clamp(*at, from, from + length), after = p + kGap, before = p - kGap - size;
            const bool  far = p >= from + length / 2;
            const float first = far ? after : before;
            place = first >= kMargin && first + size <= limit - kMargin ? first : far ? before : after;
        }
        return std::floor(std::clamp(place, kMargin, std::max(kMargin, limit - kMargin - size)));
    };
    return { axis(target.x, target.w, label.w, screen.w, pointer ? std::optional(pointer->x) : std::nullopt),
             axis(target.y, target.h, label.h, screen.h, pointer ? std::optional(pointer->y) : std::nullopt), label.w, label.h };
}

// --- Input ------------------------------------------------------------------------------------------------------

void PickerView::set_mode(CaptureMode mode) {
    options_.mode = mode;
    drag_from_.reset();
    if (mode == CaptureMode::window && read_windows) windows = read_windows();
    hover();
    if (!shows_frozen())
        for (Screen & s : screens) s.frozen = {};  // These modes show the live screens.
    if (changed) changed();
}
bool PickerView::key(KeyCode k, Mods mods, bool repeat) {
    if (finished_ || (k != key::escape && k != key::space)) return false;
    // Escape works with each modifier, because the user holds Control for the loupe.
    if (repeat || (k == key::space && (drag_from_ || mods & (mod::cmd | mod::opt | mod::ctrl | mod::shift)))) return true;
    if (k == key::escape) finish({});
    else if (options_.mode == CaptureMode::area) set_mode(CaptureMode::window);
    else if (options_.mode == CaptureMode::window) set_mode(CaptureMode::area);
    else if (options_.mode == CaptureMode::record) {
        const auto s = std::ranges::find_if(screens, [](const Screen & v) { return v.pointer.has_value(); });
        finish(ShotTarget{ .display = (s != screens.end() ? *s : screens[toolbar_screen_]).id });
    }
    return true;
}
void PickerView::finish(std::optional<ShotTarget> target) {
    if (std::exchange(finished_, true) || !done) return;
    if (target) done(Selection{ options_.mode, *target, options_.mode == CaptureMode::record && options_.mic, options_.mode == CaptureMode::record && options_.system_audio });
    else done({});
}
bool PickerView::hover() {
    const auto               s   = std::ranges::find_if(screens, [](const Screen & v) { return v.pointer.has_value(); });
    const OpenWindow * const w   = options_.mode == CaptureMode::window && s != screens.end() ? window_at({ s->frame.x + s->pointer->x, s->frame.y + s->pointer->y }) : nullptr;
    const uint32_t           now = w ? w->id : 0;
    return std::exchange(hovered_window_, now) != now;
}
const OpenWindow * PickerView::window_at(Point p) const {
    const auto w = std::ranges::find_if(windows, [&](const OpenWindow & o) { return o.frame.contains(p); });
    return w == windows.end() ? nullptr : &*w;
}

void PickerView::handle(Ui & ui, Screen & s) {
    using enum Event::Kind;
    const Event & e = ui.event();
    if (e.kind == key && this->key(e.key, e.mods, e.repeat)) return ui.take_event();
    const bool pointer = e.kind == move || e.kind == down || e.kind == up;
    if ((pointer || e.kind == modifiers) && loupe_ != ((e.mods & mod::ctrl) != 0)) loupe_ = !loupe_, ui.redraw();
    if (!pointer) return;

    const bool here = drag_from_ || Rect{ 0, 0, s.frame.w, s.frame.h }.contains(e.at);
    if (here)
        for (Screen & other : screens) other.pointer.reset();  // The event that it left another screen can be late.
    s.pointer = here ? std::optional(Point{ std::clamp(e.at.x, 0.f, s.frame.w), std::clamp(e.at.y, 0.f, s.frame.h) }) : std::nullopt;
    const bool on_toolbar = !drag_from_ && &s == &screens[toolbar_screen_] && toolbar_.contains(e.at);
    ui.cursor(on_toolbar || !here ? Cursor::arrow : Cursor::none);
    const Point global{ s.frame.x + e.at.x, s.frame.y + e.at.y };
    if (here && hover() && changed) changed();
    if (e.kind == down && !on_toolbar && here) {
        if (selects_area()) drag_from_ = s.pointer;
        else if (options_.mode == CaptureMode::screen) finish(ShotTarget{ .display = s.id });
        else if (const OpenWindow * const w = window_at(global)) finish(ShotTarget{ .display = s.id, .window = w->id, .area = w->frame });
    }
    if (e.kind == up && drag_from_) {
        const Rect r = selected_area(*std::exchange(drag_from_, {}), *s.pointer, s.frame.size(), options_.mode == CaptureMode::record);
        if (!r.empty()) finish(ShotTarget{ .display = s.id, .area = r.moved(s.frame.x, s.frame.y) });
    }
}

// --- Drawing ----------------------------------------------------------------------------------------------------

void PickerView::draw(Ui & ui, size_t index) {
    Screen & s = screens[index];
    if (ui.handling() && !finished_) handle(ui, s);
    const auto parts = scene(ui, s);
    // The pointer changes only small parts of a large screen, so only these parts draw again.
    for (const auto & [before, now] : std::views::zip(s.parts, parts))
        if (ui.handling() && dirty && (before != now || ui.event().kind == Event::Kind::move)) dirty(index, before), dirty(index, now);
    if (ui.handling()) s.parts = parts;
    if (index == toolbar_screen_) toolbar(ui);
}

std::array<Rect, 4> PickerView::scene(Ui & ui, const Screen & s) const {
    Canvas &   c      = ui.canvas();
    const Size screen = s.frame.size();
    const Rect bounds{ 0, 0, screen.w, screen.h };
    const bool on_toolbar = !drag_from_ && s.pointer && &s == &screens[toolbar_screen_] && toolbar_.contains(*s.pointer);
    std::array<Rect, 4> parts;
    auto & [selection, pointer, text, hint] = parts;

    Rect       hole, line, target;
    float      radius = 0;
    std::string name, value;
    if (drag_from_ && s.pointer) {
        if (const Rect r = selected_area(*drag_from_, *s.pointer, screen, options_.mode == CaptureMode::record); !r.empty()) {
            hole  = line = target = { std::min(r.x, screen.w - 1), std::min(r.y, screen.h - 1), std::max(r.w, 1.f), std::max(r.h, 1.f) };
            value = size_text(r.size());
        }
    } else if (options_.mode == CaptureMode::window) {
        if (const auto w = std::ranges::find(windows, hovered_window_, &OpenWindow::id); w != windows.end()) {
            line   = w->frame.moved(-s.frame.x, -s.frame.y);
            hole   = target = line.intersect(bounds);
            radius = 12;
            name = cut(w->title, 48), value = size_text(w->frame.size());
        }
    } else if (options_.mode == CaptureMode::screen && s.pointer) {
        hole = line = bounds.inset(2), target = bounds, radius = 10;
        name = cut(s.name, 48), value = size_text(screen);
    }
    veil(c, bounds, hole, radius);
    if (!hole.empty()) outline(c, line, radius), selection = line.inset(-6);

    if (s.pointer && !on_toolbar) {
        if (!selects_area()) {
            const float hair = 1 / std::max(c.scale(), 1.f);
            const Rect  disc{ std::round((s.pointer->x - 12) / hair) * hair, std::round((s.pointer->y - 12) / hair) * hair, 24, 24 };
            glass::plate(c, disc, 12);
            glass::symbol(c, disc, "camera.fill", 10, gray(255, glass::kInk));
            pointer = disc.inset(-10);
        } else if (!drag_from_) {
            pointer = crosshair(c, options_.mode, *s.pointer, screen);
        }
    }
    if (!value.empty()) {
        text = label(ui, s, name, value, target, drag_from_.has_value());
    } else if (s.pointer && !on_toolbar && !drag_from_ && (options_.mode == CaptureMode::area || options_.mode == CaptureMode::record)) {
        text = label(ui, s, {}, std::format("{:.0f}, {:.0f}", s.pointer->x, s.pointer->y), { s.pointer->x, s.pointer->y, 0, 0 }, true);
        if (options_.mode == CaptureMode::record && screen.h > 96) {
            const float w = std::min(glass::width(kHint, glass::kLead), screen.w - 56);
            const Rect  pill{ std::floor((screen.w - w) / 2 - 16), screen.h - 56 - 32, w + 32, 32 };
            glass::plate(c, pill, 16);
            c.text(pill.inset(16, 0), kHint, glass::kLead, gray(255, 0.88f));
            hint = pill.inset(-10);
        }
    }
    return parts;
}

// "Name  800 × 600", or a value next to the pointer. With Control held, the loupe is above the value.
Rect PickerView::label(Ui & ui, const Screen & s, std::string_view name, std::string_view value, Rect target, bool at_pointer) const {
    Canvas &    c    = ui.canvas();
    const Font  font = at_pointer ? glass::kBadge : glass::kClock;
    const float pad  = at_pointer ? 8.f : 11.f, h = at_pointer ? 22.f : 26.f, room = std::min(s.frame.w - 2 * (kMargin + pad), 480.f);
    const float value_w = text_width(value, font), gap = name.empty() ? 0.f : 8.f, name_w = std::min(glass::width(name), std::max(room - gap - value_w, 0.f));
    const float w    = std::ceil(name_w + gap + value_w) + 2 * pad;
    const bool  zoom = at_pointer && loupe_ && options_.mode == CaptureMode::area && s.frozen && s.frame.w > kLoupe * 4;
    const Rect  all  = label_frame(target, zoom ? Size{ std::max(w, kLoupe), kLoupe + 8 + h } : Size{ w, h }, s.frame.size(), at_pointer ? s.pointer : std::nullopt);
    if (zoom) loupe(c, s.frozen, *s.pointer, s.frame.size(), { all.x + std::floor((all.w - kLoupe) / 2), all.y, kLoupe, kLoupe });
    const Rect pill{ all.x + std::floor((all.w - w) / 2), all.bottom() - h, w, h };
    glass::plate(c, pill, h / 2);
    Rect in = pill.inset(pad, 0);
    c.text(in.cut_left(name_w + 0.5f), name, glass::kBody, gray(255, glass::kInk));
    in.x = pill.right() - pad - value_w;
    // The sign between the numbers is quiet.
    const float            strength = name.empty() ? glass::kInk : glass::kInk2;
    const std::string_view sign     = value.contains(" × ") ? " × " : ", ";
    const size_t           middle   = value.find(sign);
    for (const auto & [part, k] : { std::pair(value.substr(0, middle), 1.f), std::pair(sign, 0.56f), std::pair(value.substr(middle + sign.size()), 1.f) }) {
        const float part_w = text_width(part, font);
        c.text({ in.x, in.y, part_w + 1, in.h }, part, font, gray(255, strength * k));
        in.x += part_w;
    }
    return all.inset(-24);
}

void PickerView::toolbar(Ui & ui) {
    const bool  recording = options_.mode == CaptureMode::record;
    const float extras    = mode_width("Mic") + 2 + mode_width("Audio") + 2 + mode_width("Full Screen");
    float       modes     = glass::kPopPad - 2;
    for (const Tab & m : kModes) modes += mode_width(m.title) + 2;
    const float quiet = modes + 13 + glass::kButton + 6, wide = quiet + 13 + extras, width = quiet + (wide - quiet) * std::clamp(ui.animate(recording, 18), 0.f, 1.f);
    // The modes stay in the same place when the controls of a recording appear.
    toolbar_ = { std::max(8.f, std::min(std::floor((ui.size().w - quiet) / 2), ui.size().w - (recording ? wide : quiet) - 8)), 64, width, glass::kPillHeight };

    ui.glass(toolbar_, { .radius = glass::kPillHeight / 2, .tint = fade(glass::kSmoke, 0.5f), .clear = true, .enter = 0.92f }, [&] {
        ui.clip(toolbar_, [&] {
            Canvas &    c    = ui.canvas();
            const float mid  = toolbar_.center().y;
            const Color line = gray(255, glass::kHair + 0.04f);
            float       x    = toolbar_.x + 6;
            const auto  button = [&](std::string_view title, std::string_view symbol, const glass::ControlOptions & o) {
                const auto           s = ui.scope(title);
                const Rect           r{ x, mid - glass::kButton / 2, mode_width(title), glass::kButton };
                const glass::Control b = glass::control(ui, r, title, o);
                glass::symbol(c, { b.rect.x, b.rect.y, 32, b.rect.h }, symbol, 13, b.ink);
                c.text({ b.rect.x + 32, b.rect.y, r.w - 32, b.rect.h }, title, glass::kBody, b.ink);
                x += r.w + 2;
                return b.clicked;
            };
            // The mode in use has a lighter pill that slides to the next one.
            float at = x;
            for (const Tab & m : kModes) {
                if (m.mode == options_.mode) break;
                at += mode_width(m.title) + 2;
            }
            const float pill_w = ui.animate(mode_width(std::ranges::find(kModes, options_.mode, &Tab::mode)->title), 18), pill_x = ui.animate(at - toolbar_.x, 18);
            c.fill({ toolbar_.x + pill_x, mid - glass::kButton / 2, pill_w, glass::kButton }, gray(255, 0.18f), glass::kButton / 2);
            std::optional<CaptureMode> chosen;
            for (const Tab & m : kModes)
                if (button(m.title, m.symbol, { .on = m.mode == options_.mode, .bare = m.mode == options_.mode })) chosen = m.mode;
            if (recording) {
                glass::seam(c, x + 4, mid, 18, line);
                x += 11;
                const auto toggle = [&](std::string_view title, std::string_view on, std::string_view off, bool & value) {
                    if (button(title, value ? on : off, { .on = value, .low = !value, .bare = value })) value = !value;
                };
                toggle("Mic", "mic.fill", "mic.slash.fill", options_.mic);
                toggle("Audio", "speaker.wave.2.fill", "speaker.slash.fill", options_.system_audio);
                if (button("Full Screen", "record.circle.fill", { .fill = glass::Fill::stop })) finish(ShotTarget{ .display = screens[toolbar_screen_].id });
            }
            const Rect cancel{ toolbar_.right() - 6 - glass::kButton, mid - glass::kButton / 2, glass::kButton, glass::kButton };
            glass::seam(c, cancel.x - 7, mid, 18, line);
            if (glass::icon(ui, cancel, "xmark", "Cancel", { .low = true }, 11.5f, Weight::semibold)) finish({});
            if (chosen && *chosen != options_.mode) set_mode(*chosen);
        }, glass::kPillHeight / 2);
    });
}

}  // namespace cex
