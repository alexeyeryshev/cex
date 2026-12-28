#include "editor.hpp"

#include "../base/files.hpp"
#include "../ui/glass.hpp"
#include "editor_movie.hpp"

#include <ranges>

namespace cex {

using namespace ui;
using namespace ui::glass;
using namespace rec;

namespace {

constexpr float  kSide = 28, kVideoLane = 56, kWaveLane = 26, kLaneGap = 4, kReach = 12, kRadius = 22, kPad = 16;
constexpr double kMaxZoom = 8, kSpeeds[] = { 0.5, 1, 1.5, 2 };
constexpr Font   kText{ .size = 12.5f }, kName{ .size = 12.5f, .weight = Weight::medium }, kSegment{ .size = 12, .weight = Weight::medium }, kNote{ .size = 12 }, kNumbers{ .size = 12, .digits = true },
    kRuler{ .size = 11, .digits = true };

struct Look {
    bool                 dark;
    Color                window, card, well, lane, field, text, quiet, line, rim, edge, dim, scrim, needle, halo;
    std::array<Color, 2> wave, wave_ink;  // The microphone is blue, and the Mac is green.
};
constexpr Look kDark{ true, rgb(0x1c1c1e), gray(255, 0.06f), gray(0, 0.30f), rgb(0x2e2e30), gray(255, 0.10f), gray(255, 0.96f), gray(255, 0.62f), gray(255, 0.12f), gray(255, 0.08f),
                      gray(0, 0.30f), rgb(0x141416, 0.72f), gray(0, 0.46f), kWhite, gray(0, 0.33f), { rgb(0x233247), rgb(0x1f372d) }, { rgb(0x8bb2ed), rgb(0x9ad7bd) } };
constexpr Look kLight{ false, rgb(0xf3f3f6), gray(0, 0.04f), gray(255, 0.90f), rgb(0xe4e4e8), gray(0, 0.06f), gray(0, 0.88f), gray(0, 0.56f), gray(0, 0.12f), gray(0, 0.08f),
                       gray(255, 0.60f), rgb(0xf7f7f9, 0.70f), gray(0, 0.24f), rgb(0x161616), gray(255, 0.53f), { rgb(0xe8f1f7), rgb(0xe4f3eb) }, { rgb(0x436895), rgb(0x1a6650) } };

struct Source {
    std::string_view name, mark;
    float            size;
    bool ClipInfo::*has;
    Volume Edits::*volume;
};
constexpr Source kSounds[] = { { "Microphone", "mic.fill", 12.4f, &ClipInfo::microphone, &Edits::microphone }, { "System audio", "speaker.wave.2.fill", 12.09f, &ClipInfo::system, &Edits::system } };
constexpr std::pair<std::string_view, bool Layers::*> kLayers[] = { { "Camera", &Layers::camera }, { "Drawing", &Layers::drawing }, { "Clicks", &Layers::clicks }, { "Shortcuts", &Layers::shortcuts } };
constexpr std::pair<std::string_view, double> kQualities[] = { { "Low", 0.25 }, { "Medium", 0.45 }, { "Good", 0.70 }, { "High", 1 }, { "Maximum", 1.4 } };

std::string clock(double seconds) {
    const auto ms = std::llround(std::max(seconds, 0.0) * 1000);
    return std::format("{}:{:02}.{:02}", ms / 60'000, ms / 1000 % 60, ms / 10 % 100);
}
// The distance of two numbers on the ruler.
double ruler_step(double span, float width, bool all) {
    const double least = std::max(span * (all ? 60 : 92) / width, all ? 1.0 : 0.0);
    for (double unit = 1;; unit *= 10)
        for (const double step : { 0.1, 0.25, 0.5, 1.0, 2.0, 5.0 })
            if (step * unit >= least) return step * unit;
}
// A size for the export. 0 is the size of the movie, and other numbers are the longer side.
std::string size_label(Pixels size, int edge) {
    const Pixels s = export_size(size, edge);
    return edge ? std::format("{} × {}", s.w, s.h) : std::format("Original ({} × {})", s.w, s.h);
}
// A click on another place closes a popover. The button that opened it does this too, after the click.
bool leaves(const Ui & ui, Rect popover, Rect button) {
    return ui.handling() && ui.event().kind == Event::Kind::down && !popover.contains(ui.pointer()) && !button.contains(ui.pointer());
}

}  // namespace

// The window for one movie.
struct RecordingEditor::View : NoCopy {
    enum class Popover : uint8_t { none, audio, layers, shortcuts, send, sheet };

    RecordingEditor &            editor;
    std::shared_ptr<EditorMovie> movie;
    EditorMovie &                m = *movie;  // Short, because each function uses it.
    Look                         p = kDark;
    Size                         window = kWindow;
    struct {
        bool compact, stacked, narrow;  // A small window has less text, two rows in the header, and small buttons.
        Rect header, video, transport, frames, well, tracks, footer;
    } at{};

    double                zoom = 1, from = 0;  // The timeline shows the movie from the time `from`.
    std::optional<double> hover;               // The time under the pointer.
    bool                  drags = false, plays_after_drag = false;
    double Edits::*       held   = nullptr;  // The end of the movie that a drag moves. Null: the current time.
    float                 grab   = 0;        // From the pointer to this end.
    bool                  covers = false;    // Something is over the video.

    Popover                    popover = Popover::none;
    Rect                       opener;    // The button of the popover.
    std::optional<std::string> new_name;  // While the user types it.
    std::string                query;     // In "Send to".
    int                        chosen    = 0;   // The row there.
    bool                       size_menu = false;
    ExportOptions              options;
    std::array<bool, 2>        with{};  // The sounds of the export.

    View(RecordingEditor & e, const std::string & path) : editor(e), movie(std::make_shared<EditorMovie>(e.system_, path)) {
        m.redraw = [this](bool all) {
            if (editor.window_) all ? editor.window_->redraw() : editor.window_->redraw(at.transport.unite(at.well));
        };
        m.opened = [this] {
            load_film();
            if (!editor.window_) return;
            editor.window_->set_title(file_name(m.path));
            m.player->attach(*editor.window_, [this](Canvas & c) { draw_over(c); });
        };
        start(m.load());
    }
    void close() {  // The window runs the function that calls this.
        on_main([e = &editor, alive = editor.alive_.weak()] {
            if (!alive.expired()) e->close();
        });
    }

    // --- The window ---------------------------------------------------------------------------------------------

    void draw(Ui & ui) {
        window = ui.size();
        p      = ui.theme().dark ? kDark : kLight;
        if (popover != Popover::sheet) keys(ui);
        arrange();
        ui.canvas().box(ui.bounds(), p.window, { p.line, 0.5f }, kRadius);
        draw_header(ui);
        ui.canvas().fill(at.video, kBlack, 12);
        if (!editor.window_) {
            draw_over(ui.canvas());
        } else if (m.player && !ui.handling() && !ui.drawing()) {
            const bool over = hover || popover == Popover::sheet || layers_show(m.edits.layers, m.time);
            m.player->place(at.video, 12, std::exchange(covers, over) || over);
        }
        draw_transport(ui);
        if (m.precise) draw_frames(ui);
        draw_timeline(ui);
        draw_footer(ui);
        draw_popover(ui);
    }

    void arrange() {
        const float tracks = kVideoLane + sounds() * (kLaneGap + kWaveLane);
        Rect        in     = Rect{ 0, 0, window.w, window.h }.inset(6);
        at        = { .compact = window.w <= 750, .stacked = window.w <= 530, .narrow = window.w <= 410 };
        at.header = in.cut_top(at.stacked ? 2 * kSide + 2 : kSide);
        in.cut_top(6), in.cut_bottom(6);
        at.footer = in.cut_bottom(kSide);
        in.cut_bottom(12);
        at.well   = in.cut_bottom(48 + tracks);
        at.tracks = { at.well.x + 12, at.well.y + 40, at.well.w - 24, tracks };
        if (m.precise) in.cut_bottom(16), at.frames = in.cut_bottom(((in.w - 6 * kLaneGap) / 7 - 4) * 116 / 220 + 25);
        in.cut_bottom(8);
        at.transport = in.cut_bottom(kButton);
        in.cut_bottom(8);
        at.video = in;
    }
    [[nodiscard]] float sounds() const { return static_cast<float>(m.info().microphone + m.info().system); }

    void keys(Ui & ui) {
        if (new_name || popover == Popover::send) return;  // A text field has the keys.
        if (ui.key(key::escape)) {
            if (size_menu) size_menu = false;
            else if (popover == Popover::none) close();
            else if (!m.progress) popover = Popover::none;
        }
        constexpr KeyCode kE = 14;
        if (ui.command(key::w)) close();
        if (ui.command(key::c)) m.copy();
        if (ui.command(kE) || ui.command(key::s)) toggle(Popover::sheet);
        if (popover != Popover::none) return;
        if (ui.key(key::space)) m.play(!m.playing);
        for (const auto & [k, way] : { std::pair(key::left, -1), std::pair(key::right, 1) }) {
            if (ui.key(k)) m.seek(m.time + way * m.frame());
            if (ui.key(k, mod::left_shift)) m.seek(m.time + way);
        }
        const std::string typed = lower(ui.typed());
        if (typed == "l") m.loops = !m.loops;
        if (typed == "p") toggle_frames();
        if (typed == "r") m.reset();
        if (typed == "i") m.trim(&Edits::start, m.time);
        if (typed == "o") m.trim(&Edits::end, m.time);
        if (typed == ",") m.seek(m.time - m.frame());
        if (typed == ".") m.seek(m.time + m.frame());
        if (typed == "?") toggle(Popover::shortcuts);
    }
    void toggle_frames() { m.precise = !m.precise, start(m.load_frames()); }
    void toggle(Popover which) {
        popover   = popover == which ? Popover::none : which;
        size_menu = false;
        query.clear(), chosen = 0;
        for (size_t i = 0; i < std::size(kSounds); ++i) with[i] = (m.edits.*kSounds[i].volume).on;
    }

    Control button(Ui & ui, Rect r, std::string_view label, ControlOptions o = {}, Here here = {}) { return o.dark = p.dark, control(ui, r, label, o, here); }
    bool    icon(Ui & ui, Rect r, std::string_view label, std::string_view symbol, float size, ControlOptions o = {}, bool bright = false, Here here = {}) {
        const Control b = button(ui, r, label, o, here);
        glass::symbol(ui.canvas(), b.rect.center(), symbol, size, fade(o.on || bright ? p.text : p.quiet, o.enabled ? 1 : 0.35f));
        return b.clicked;
    }
    void draw_switch(Ui & ui, Rect row, bool on, bool enabled = true) {
        const auto dim = ui.canvas().alpha(enabled ? 1 : 0.45f);
        green_switch(ui, row.at_right({ 34, 20 }), on && enabled, p.dark);
    }
    void divider(Ui & ui, Rect r) { ui.canvas().fill({ r.x, r.y, r.w, 0.5f }, p.line); }

    void draw_header(Ui & ui) {
        Canvas &   c   = ui.canvas();
        Rect       top = { at.header.x, at.header.y, at.header.w, kSide }, low = Rect(at.header).cut_bottom(kSide);  // One row in a wide window.
        const Rect x   = top.cut_right(kSide);
        if (icon(ui, x, "Close", "xmark", 11.2f, {}, ui.hovers(x))) close();
        top.cut_right(6);
        if (!at.stacked) low.w = top.w;

        const bool labels = !at.compact || (at.stacked && !at.narrow);
        const auto opens  = [&](Popover which, std::string_view name, std::string_view symbol, float size) {
            const auto  s    = ui.scope(name);
            const bool  open = popover == which;
            const float w    = width(name, kText);
            const Rect  r    = low.cut_right(36 + (labels ? 4 + w : 0) + (at.compact ? 0 : 18));
            low.cut_right(6);
            if (button(ui, r, name, { .on = open }).clicked) toggle(which);
            if (open) opener = r;
            glass::symbol(c, Point{ r.x + 18, r.center().y }, symbol, size, open || !labels ? p.text : p.quiet);
            if (labels) c.text({ r.x + 30, r.y, w + 2, r.h }, name, kText, p.text);
            if (!at.compact) glass::symbol(c, Point{ r.right() - 17, r.center().y }, "chevron.down", 8.4f, p.quiet);
        };
        if (sounds() > 0) opens(Popover::audio, "Audio", "slider.horizontal.3", 12.8f);
        opens(Popover::layers, "Layers", "square.3.layers.3d", 13.76f);

        const std::string pixels = m.clip ? std::format("{} × {}", m.info().size.w, m.info().size.h) : "";
        const Font        font{ .size = at.compact && !at.stacked ? 11.f : 12.f, .digits = true };
        const Rect        where = low.cut_right(width(pixels, font));
        c.text({ where.x, where.y, where.w + 2, where.h }, pixels, font, p.quiet, Align::right);
        if (m.changed()) {
            low.cut_right(6);
            Rect r = low.cut_right(36 + (at.compact ? 0 : 4 + width("Reset", kName)));
            if (at.stacked) r.x = at.header.x;
            const Control b   = button(ui, r, "Reset");
            const Color   ink = b.touch.hover ? p.text : p.quiet;
            glass::symbol(c, Point{ r.x + 18, r.center().y }, "arrow.counterclockwise", 12, ink);
            if (!at.compact) c.text({ r.x + 30, r.y, r.w, r.h }, "Reset", kName, ink);
            if (b.clicked) m.reset();
        }
        draw_name(ui, top, std::max(at.stacked ? top.w : low.w - 6, kSide));
    }

    // The name of the file. A click changes it.
    void draw_name(Ui & ui, Rect r, float room) {
        const std::string name = file_name(m.path);
        r.w                    = std::min(room, width(name, kText) + 14);
        if (!new_name) {
            const Control b = button(ui, r, name);
            ui.canvas().text(r.inset(6, 0), name, kText, p.text);
            if (b.touch.hover) ui.cursor(Cursor::text);
            if (b.clicked) new_name = m.name(), popover = Popover::none;
            return;
        }
        r.w = std::min(room, std::max(r.w + 16, 160.f));
        ui.canvas().box(r, p.field, { kBlue, 2 }, 8);
        const FieldResult f = ui.text_field(r.inset(6, 0), *new_name, { .font = kText, .boxed = false, .focus = true, .label = "Name", .color = p.text });
        if (!f.submitted && !f.cancelled && !leaves(ui, r, r)) return;
        ui.focus_none();
        const std::string typed = *std::exchange(new_name, std::nullopt);
        if (!f.cancelled) m.rename(typed);
    }

    // On the picture of the movie. The player calls this too.
    void draw_over(Canvas & c) {
        if (!m.clip) return;
        const float w = static_cast<float>(m.info().size.w), h = static_cast<float>(m.info().size.h), k = std::min(at.video.w / w, at.video.h / h);
        const Rect  video = at.video.centered({ w * k, h * k });
        const auto  in    = c.clip(at.video, 12);
        if (!editor.window_) c.image(video, m.picture(m.time), 0, Fit::stretch);  // A picture of the editor has no player.
        rec::draw_layers(c, video, m.edits.layers, m.time);
        if (hover) {
            const Image picture = m.picture(*hover);
            const float peek_w = std::min(at.well.w, 164.f), picture_h = picture ? (peek_w - 10) * 162 / 308 : 0, peek_h = picture_h + 30;
            const Rect  peek{ std::clamp(x_of(*hover) - peek_w / 2, at.well.x, at.well.right() - peek_w), at.video.bottom() - 8 - peek_h, peek_w, peek_h };
            plate(c, peek, 10);
            c.image({ peek.x + 5, peek.y + 5, peek_w - 10, picture_h }, picture, 5, Fit::stretch);
            c.text({ peek.x, peek.bottom() - 24, peek_w, 20 }, std::format("{:.2f}s", *hover), kBadge, gray(255, kInk), Align::center);
        }
        if (editor.window_ && popover == Popover::sheet) c.fill(at.video, p.scrim);
    }

    void draw_transport(Ui & ui) {
        const bool small = at.stacked;
        Rect       left = at.transport.inset(6, 0), right = left, middle = at.transport.centered({ 100, kButton });
        const Font font{ .size = at.compact ? 11.f : 12.f, .digits = true };
        const auto text = [&](const std::string & s, Color color) {
            const float w = width(s, font);
            ui.canvas().text({ left.x, left.y, w + 2, left.h }, s, font, color);
            left.cut_left(w);
        };
        text(clock(m.time), p.text);
        if (!at.compact) text(" / " + clock(m.info().seconds), p.quiet);
        left.cut_left(small ? 0 : 4);
        const Rect speed = left.cut_left(small && m.speed == std::round(m.speed) ? 34 : 46).inset(0, 2);
        if (button(ui, speed, "Speed").clicked) {
            const auto now = std::ranges::find(kSpeeds, m.speed);
            m.speed        = now + 1 == std::end(kSpeeds) ? kSpeeds[0] : now[1];
            if (m.playing) m.player->play(m.speed);
        }
        ui.canvas().text(speed, std::format("{:g}×", m.speed), { .size = small ? 11.5f : 12.5f }, p.text, Align::center);
        left.cut_left(small ? 0 : 2);
        if (icon(ui, left.cut_left(kButton), "Loop", "repeat", 13.26f, { .on = m.loops })) m.loops = !m.loops;

        middle.x = std::floor(middle.x);
        if (icon(ui, middle.cut_left(kButton), "Previous Frame", "backward.frame.fill", 12.92f, {}, true)) m.seek(m.time - m.frame());
        if (icon(ui, middle.cut_left(36), m.playing ? "Pause" : "Play", m.playing ? "pause.fill" : "play.fill", 16.8f, {}, true)) m.play(!m.playing);
        if (icon(ui, middle, "Next Frame", "forward.frame.fill", 12.92f, {}, true)) m.seek(m.time + m.frame());

        if (icon(ui, right.cut_right(kButton), "Precision", "film", 13.6f, { .on = m.precise })) toggle_frames();
        right.cut_right(small ? 2 : 12);
        const float side = small ? 16 : 24, sign = small ? 6.2f : 10.9f;
        const float slider_w = small ? std::clamp((at.transport.w - 100) / 2 - 44 - 2 * side, side, 44.f) : at.compact ? 72 : std::clamp(window.w * 0.1f, 72.f, 120.f);
        if (icon(ui, right.cut_right(side).inset(0, 2), "Zoom In", "plus", sign, { .enabled = zoom < kMaxZoom - 0.01 })) set_zoom(zoom + 1);
        right.cut_right(2);
        float value = static_cast<float>(zoom);
        if (slider(ui, right.cut_right(slider_w).inset(0, 6), value, 1, kMaxZoom, "Zoom", 14, p.dark)) set_zoom(value);
        right.cut_right(2);
        if (icon(ui, right.cut_right(side).inset(0, 2), "Zoom Out", "minus", sign, { .enabled = zoom > 1.01 })) set_zoom(zoom - 1);
    }

    // Seven frames around the current time.
    void draw_frames(Ui & ui) {
        Canvas &    c      = ui.canvas();
        Rect        in     = at.frames;
        const float w      = (in.w - 6 * kLaneGap) / 7;
        const long  middle = std::lround(m.time / m.frame());
        for (long i = -3; i <= 3; ++i) {
            const auto        s = ui.scope(static_cast<uint64_t>(i + 3));
            const Rect        r = in.cut_left(w), picture{ r.x + 3, r.y + 3, w - 6, r.h - 26 };
            const double      time  = std::clamp(static_cast<double>(middle + i) * m.frame(), 0.0, m.info().seconds);
            const std::string label = std::format("Frame {}", std::max(middle + i, 0l) + 1);
            const Touch       t     = ui.touch(r, { .label = label, .cursor = Cursor::hand });
            in.cut_left(kLaneGap);
            if (!i || t.hover) c.fill(r, p.field, 8);
            if (!i) c.border(r, { p.text, 1.5f }, 8);
            c.fill(picture, kBlack, 5);
            c.image(picture, m.picture(time), 5, Fit::stretch);
            c.text({ r.x, r.bottom() - 21, w, 19 }, label, kRuler, i ? p.quiet : p.text, Align::center);
            if (t.clicked) m.seek(time);
        }
    }

    void draw_footer(Ui & ui) {
        const bool busy = m.progress.has_value();
        Rect       in   = at.footer;
        const Rect help = in.cut_left(kSide);
        if (icon(ui, help, "Keyboard Shortcuts", "keyboard", 13.26f, { .on = popover == Popover::shortcuts })) toggle(Popover::shortcuts);
        if (popover == Popover::shortcuts) opener = help;

        const auto text_button = [&](std::string_view label, float pad, float gap, Fill fill, bool on) {
            const auto    s = ui.scope(label);
            const Font    font{ .size = at.stacked ? 11.5f : 13.f, .weight = fill == Fill::quiet ? Weight::regular : Weight::medium };
            const Control b = button(ui, in.cut_right(width(label, font) + 2 * pad), label, { .fill = fill, .on = on, .enabled = !busy });
            ui.canvas().text(b.rect, label, font, busy ? p.quiet : fill == Fill::solid ? b.ink : p.text, Align::center);
            in.cut_right(gap);
            return b;
        };
        const float pad = at.narrow ? 6 : 12;
        if (text_button("Export", at.narrow ? 6 : at.stacked ? 10 : 16, 8, busy ? Fill::soft : Fill::solid, false).clicked) toggle(Popover::sheet);
        const Control send = text_button("Send to", pad, 6, Fill::quiet, popover == Popover::send);
        if (send.clicked) toggle(Popover::send);
        if (popover == Popover::send) opener = send.rect;
        if (text_button(m.copied ? "Copied" : "Copy", pad, 8, Fill::quiet, false).clicked) m.copy();
        in.cut_left(8);
        ui.canvas().text(in, m.note.empty() ? std::format("{:.2f}s selected", m.edits.end - m.edits.start) : m.note, { .size = at.narrow ? 11.f : 12.f, .digits = true }, p.quiet);
    }

    // --- The timeline -------------------------------------------------------------------------------------------

    [[nodiscard]] double span() const { return std::max(m.info().seconds, 1e-3) / zoom; }
    [[nodiscard]] float  x_of(double t) const { return at.tracks.x + static_cast<float>((t - from) / span()) * at.tracks.w; }
    [[nodiscard]] double time_at(float x) const { return from + std::clamp<double>((x - at.tracks.x) / at.tracks.w, 0, 1) * span(); }
    [[nodiscard]] bool   shows(double t) const { return t >= from - 1e-6 && t <= from + span() + 1e-6; }

    void set_zoom(double to) {
        zoom = std::clamp(to, 1.0, kMaxZoom);
        from = std::clamp(m.time - span() / 2, 0.0, std::max(m.info().seconds - span(), 0.0));
        load_film();
    }
    void load_film() { start(m.load_film(std::clamp(static_cast<int>(std::lround(8 * zoom)), 8, 20))); }  // A larger zoom needs more pictures.

    // The pointer moves the current time, or an end of the movie if it is near to it.
    void drag_timeline(Ui & ui) {
        const Touch t = ui.touch(at.well, { .label = "Timeline", .role = "image", .cursor = Cursor::resize_x, .enabled = m.clip != nullptr });
        if (!ui.handling()) return;
        const Event &         e = ui.event();
        std::optional<double> now;
        if (t.hover && !t.press && popover == Popover::none) now = std::clamp(time_at(t.at.x), m.edits.start, m.edits.end);
        if (std::exchange(hover, now) != now) ui.redraw();
        if (e.kind == Event::Kind::scroll && t.hover && zoom > 1.001) {
            const float d = std::abs(e.scroll.x) > std::abs(e.scroll.y) ? e.scroll.x : e.scroll.y;
            from          = std::clamp(from - d / at.tracks.w * span(), 0.0, m.info().seconds - span());
            ui.take_event(), ui.redraw();
        }
        if (!t.press) return;
        if (e.kind == Event::Kind::down) {
            const float a = x_of(m.edits.start) - t.at.x, b = x_of(m.edits.end) - t.at.x;
            const bool  first = std::abs(a) < std::abs(b) || (a == b && a >= 0);
            held             = t.at.y < at.tracks.y || std::min(std::abs(a), std::abs(b)) > kReach ? nullptr : first ? &Edits::start : &Edits::end;
            grab             = !held ? 0 : first ? a : b;
            drags            = true;
            plays_after_drag = m.playing;
            m.play(false);
        }
        const double to = time_at(t.at.x + grab);
        if (!held) m.seek(to, false);
        else if (e.kind == Event::Kind::move) m.trim(held, to);
        ui.redraw();
        if (e.kind != Event::Kind::up) return;
        drags = false;
        m.seek(m.time);
        if (plays_after_drag) m.play(true);
    }

    void draw_timeline(Ui & ui) {
        drag_timeline(ui);
        Canvas & c = ui.canvas();
        c.box(at.well, p.well, { p.rim, 0.5f }, 12);
        if (!m.clip || !c.shows(at.well)) return;
        draw_ruler(c);
        draw_lanes(c);
        const Rect  r = at.tracks;
        const float a = std::clamp(x_of(m.edits.start), r.x, r.right()), b = std::clamp(x_of(m.edits.end), r.x, r.right()), now = x_of(m.time), top = r.y - 9;
        c.fill({ r.x, r.y, a - r.x, r.h }, p.dim);
        c.fill({ b, r.y, r.right() - b, r.h }, p.dim);

        const auto needle = [&](float x, float alpha) {
            c.fill({ x - 1, top, 2, r.h + 9 }, fade(p.halo, alpha));
            c.fill({ x - 0.5f, top, 1, r.h + 9 }, fade(p.needle, alpha));
        };
        if (hover)
            if (const float x = x_of(*hover); std::min({ std::abs(x - a), std::abs(x - b), std::abs(x - now) }) >= 7) needle(x, 0.45f);
        if (shows(m.time)) {
            needle(now, 1);
            c.fill({ now - 5, top - 8, 10, 7 }, p.needle, 2);
            c.fill(Path().move({ now - 4, top - 1 }).line({ now + 4, top - 1 }).line({ now, top + 3 }).close(), p.needle);
        }
        for (const double end : { m.edits.start, m.edits.end }) {
            if ((!hover && !drags) || !shows(end)) continue;
            const Rect grip = Rect{ x_of(end) - 5, r.y, 10, r.h }.centered({ 10, std::min(64.f, r.h) });
            c.box(grip, p.needle, { p.edge, 0.5f }, 5);
            c.fill(grip.centered({ 2, 12 }), p.window, 1);
        }
    }

    void draw_ruler(Canvas & c) {
        const double step = ruler_step(span(), at.tracks.w, zoom <= 1.001);
        for (double t = std::ceil(from / step) * step; t <= from + span() + 1e-6 && t < m.info().seconds - 1e-6; t += step) {
            const long        ms   = std::lround(t * 1000);
            const std::string text = std::format("{:02}:{:02}", ms / 60'000, ms / 1000 % 60) + (step < 0.999 ? std::format(".{:02}", ms / 10 % 100) : "");
            const float       w = width(text, kRuler), x = x_of(t), left = t < 1e-6 ? x : x - w / 2;
            if (left < at.tracks.x || left + w > at.tracks.right()) continue;
            c.text({ left, at.well.y + 8, w + 2, 14 }, text, kRuler, p.quiet);
            c.fill({ x, at.well.y + 25, 1, 6 }, fade(p.quiet, 0.32f));
        }
    }

    // The film, and the sounds below it.
    void draw_lanes(Canvas & c) {
        const double length = m.info().seconds;
        Rect         lanes = at.tracks, lane = lanes.cut_top(kVideoLane);
        {
            const auto  in    = c.clip(lane, 5);
            const float zero  = x_of(0), all = x_of(length) - zero;
            const int   count = std::max(4, static_cast<int>(std::lround(all / 106)));
            const float cell  = all / static_cast<float>(count);
            c.fill(lane, p.lane);
            for (int i = std::max(0, static_cast<int>((lane.x - zero) / cell)); i < count; ++i) {
                const float x = zero + static_cast<float>(i) * cell;
                if (x >= lane.right()) break;
                c.image({ std::floor(x), lane.y, std::ceil(x + cell) - std::floor(x), lane.h }, m.picture(length * (i + 0.5) / count), 0, Fit::stretch);
            }
        }
        for (size_t i = 0; i < std::size(kSounds); ++i) {
            if (!(m.info().*kSounds[i].has)) continue;
            lanes.cut_top(kLaneGap);
            lane              = lanes.cut_top(kWaveLane);
            const auto & wave = m.loudness[i];
            const float  gain = (m.edits.*kSounds[i].volume).gain(), alpha = gain > 0.001f ? 1 : 0.25f;
            const auto   in   = c.clip(lane, 5);
            const auto   part = [&](float x) { return time_at(x) / length * static_cast<double>(wave.size()); };
            c.fill(lane, fade(p.wave[i], alpha));
            for (float x = lane.x; x < lane.right() && !wave.empty(); x += 3) {
                const size_t first = std::min(static_cast<size_t>(part(x)), wave.size() - 1), last = std::clamp(static_cast<size_t>(std::ceil(part(x + 3))), first + 1, wave.size());
                const float  loudest = std::ranges::max(std::span(wave).subspan(first, last - first)), half = std::max(0.75f, loudest * (0.25f + 0.75f * gain) * (kWaveLane / 2 - 1));
                c.fill({ x, lane.center().y - half, 1.5f, 2 * half }, fade(p.wave_ink[i], alpha));
            }
        }
    }

    // --- The popovers -------------------------------------------------------------------------------------------

    void pane(Ui & ui, Rect r, float radius, const Fn<void()> & body, Here here = {}) {
        ui.glass(r, { .radius = radius, .dark = p.dark, .tint = fade(p.dark ? kSmoke : kPaper, 0.4f), .enter = 0.94f }, [&] {
            body();
            ui.touch(r);  // A click between the controls does nothing.
        }, here);
    }

    void draw_popover(Ui & ui) {
        const float right = at.header.right() - (at.stacked ? 0 : kSide + 6), below = at.header.bottom() + 6, above = at.footer.y - 6;
        Rect        r;
        void (View::*body)(Ui &, Rect) = nullptr;
        switch (popover) {
            case Popover::none:      return;
            case Popover::sheet:     return ui.overlay(ui.bounds(), [&] { draw_sheet(ui); });
            case Popover::audio:     r = { right - 292, below, 292, 73 * sounds() - 1 }, body = &View::draw_audio; break;
            case Popover::layers:    r = { right - 292, below, 292, m.info().layers ? 156.f : 204.f }, body = &View::draw_layers; break;
            case Popover::shortcuts: r = { at.header.x, above - 320, 318, 320 }, body = &View::draw_shortcuts; break;
            case Popover::send:      r = { std::min(opener.right(), at.header.right()) - 332, above - 210, 332, 210 }, body = &View::draw_send; break;
        }
        r.x = std::max(r.x, at.header.x);
        pane(ui, r, kPopRadius, [&] { (this->*body)(ui, r); });
        if (leaves(ui, r, opener)) popover = Popover::none, ui.redraw();
    }

    void draw_audio(Ui & ui, Rect r) {
        Canvas & c = ui.canvas();
        r          = r.inset(kPad, 0);
        for (bool first = true; const Source & sound : kSounds) {
            if (!(m.info().*sound.has)) continue;
            if (!std::exchange(first, false)) divider(ui, r.cut_top(1));
            const auto s      = ui.scope(sound.name);
            Volume &   v      = m.edits.*sound.volume;
            const auto before = v;
            Rect       block  = r.cut_top(72).inset(0, 6);
            const Rect head   = block.cut_top(32);
            if (ui.touch(head, { .label = sound.name, .value = v.on ? "1" : "0", .role = "switch", .cursor = Cursor::hand }).clicked) v.on = !v.on;
            glass::symbol(c, Point{ head.x + 8, head.center().y }, sound.mark, sound.size, p.quiet);
            c.text({ head.x + 22, head.y, head.w - 62, head.h }, sound.name, kLead, p.text);
            draw_switch(ui, head, v.on);

            block.cut_top(4);
            const Rect line    = block.cut_top(24);
            float      percent = static_cast<float>(v.percent);
            {
                const auto dim = c.alpha(v.on ? 1 : 0.45f);
                if (slider(ui, { line.x, line.y + 2, line.w - 42, 20 }, percent, 0, 100, std::format("{} Volume", sound.name), 14, p.dark) && v.on) v.percent = static_cast<int>(std::lround(percent));
            }
            c.text(line, v.on ? std::format("{}%", v.percent) : "Off", kNumbers, p.quiet, Align::right);
            if (v != before && m.player) m.player->set_volumes(m.edits);
        }
    }

    void draw_layers(Ui & ui, Rect r) {
        Canvas &     c    = ui.canvas();
        const auto & have = m.info().layers;
        r                 = r.inset(kPad, kPopPad);
        for (const auto & [name, layer] : kLayers) {
            const auto s     = ui.scope(name);
            const Rect line  = r.cut_top(36);
            const bool there = have && (*have).*layer, on = there && m.edits.layers.*layer;
            if (button(ui, line.inset(-10, 1), name, { .enabled = there, .radius = kRowRadius }).clicked) m.edits.layers.*layer = !on;
            c.text(line, name, kLead, there ? p.text : p.quiet);
            if (have && !there) c.text({ line.x, line.y, line.w - 42, line.h }, "Not captured", kNote, p.quiet, Align::right);
            draw_switch(ui, line, on, there);
        }
        if (have) return;
        divider(ui, r);
        c.text(Point{ r.x, r.y + 10 }, TextBlock("Separate layers are unavailable for this recording", kNote, p.quiet, r.w, 15));
    }

    void draw_shortcuts(Ui & ui, Rect r) {
        struct Line {
            std::string_view label, key, other = {};
        };
        static constexpr Line kPlayback[] = { { "Play or pause", "Space" }, { "Loop selection", "L" }, { "Precision", "P" } };
        static constexpr Line kEdit[]     = { { "Step one frame", "←", "→" }, { "Jump one second", "Shift", "← / →" }, { "Set start or end", "I", "O" }, { "Reset edits", "R" } };
        Canvas &   c     = ui.canvas();
        r                = r.inset(kPad);
        const Rect title = r.cut_top(21);
        c.text(title, "Keyboard shortcuts", kStrong, p.text);
        c.text(title, "?", kNote, p.quiet, Align::right);
        for (const auto & [name, lines] : { std::pair("Playback", std::span<const Line>(kPlayback)), std::pair("Edit", std::span<const Line>(kEdit)) }) {
            r.cut_top(12);
            c.text(r.cut_top(20), name, kHead, p.quiet);
            for (const Line & line : lines) {
                const bool last = &line == &lines.back();
                Rect       in   = r.cut_top(last ? 29 : 28);
                c.text(in, line.label, kLead, p.text);
                for (const auto key : { line.other, line.key }) {
                    if (key.empty()) continue;
                    const Rect cap = in.cut_right(std::max(20.f, width(key, kSmall) + 12)).inset(0, (in.h - 20) / 2);
                    c.fill(cap, ink(p.dark, 0.12f), 5.5f);
                    c.text(cap, key, kSmall, ink(p.dark, 0.80f), Align::center);
                    in.cut_right(4);
                }
                if (!last) divider(ui, r.cut_top(1));
            }
        }
    }

    void draw_send(Ui & ui, Rect r) {
        static constexpr std::pair<std::string_view, void (*)(View &)> kAll[] = {
            { "Reveal in Finder", [](View & v) { v.editor.system_.reveal(v.m.path); } },
            { "Save As…", [](View & v) { v.save(); } },
            { "Open in QuickTime Player", [](View & v) { v.editor.system_.quicktime(v.m.path); } },
        };
        Canvas &   c      = ui.canvas();
        r                 = r.inset(kPopPad);
        const Rect search = r.cut_top(kButton);
        glass::symbol(c, Point{ search.x + 16, search.center().y }, "magnifyingglass", 12.47f, p.quiet);
        const FieldResult f = ui.text_field({ search.x + 32, search.y, search.w - 40, search.h }, query,
                                            { .placeholder = "Search sessions", .font = kLead, .boxed = false, .focus = true, .color = p.text });
        divider(ui, { search.x + 8, search.bottom() + 2.5f, search.w - 16, 0 });
        r.cut_top(kPopPad);

        const std::string find = lower(trim(query));
        const auto        rows = kAll | std::views::filter([&](const auto & a) { return lower(a.first).contains(find); }) | std::ranges::to<std::vector>();
        const int         n    = static_cast<int>(rows.size());
        if (f.changed) chosen = 0;
        if (n && ui.key(key::down)) chosen = (chosen + 1) % n;
        if (n && ui.key(key::up)) chosen = (chosen + n - 1) % n;
        auto run = n && f.submitted ? rows[static_cast<size_t>(chosen)].second : nullptr;
        for (int i = 0; const auto & [name, action] : rows) {
            const auto s    = ui.scope(name);
            const Rect line = r.cut_top(kButton);
            if (button(ui, line, name, { .on = i++ == chosen, .radius = kRowRadius }).clicked) run = action;
            glass::symbol(c, Point{ line.x + 16, line.center().y }, "text.bubble", 12.6f, p.quiet);
            c.text({ line.x + 32, line.y, line.w - 42, line.h }, name, kLead, p.text);
        }
        if (rows.empty()) c.text(r.cut_top(kButton).inset(8, 0), "No sessions match", kNote, p.quiet);
        if (!run && !f.cancelled) return;
        ui.focus_none();
        popover = Popover::none;
        if (run) run(*this);
    }

    // --- The export ---------------------------------------------------------------------------------------------

    void save() {
        // The panel of macOS has a loop of its own, so it cannot run inside of a view.
        on_main([this, open = std::weak_ptr(movie)] {
            if (open.expired() || !m.clip || m.progress) return;
            const std::string to = editor.system_.choose_path(m.name() + ".mp4", folder_of(m.path));
            if (open.expired() || to.empty() || m.progress) return;
            Edits edits = m.edits;
            for (size_t i = 0; i < std::size(kSounds); ++i) (edits.*kSounds[i].volume).on = with[i];
            start(m.save(to, edits, options, [&e = editor, to] {
                if (to == e.view_->m.path) e.open(to);  // The user replaced the recording.
                e.view_->popover = Popover::none;
                e.view_->m.say("Exported");
            }));
        });
    }

    void draw_sheet(Ui & ui) {
        keys(ui);
        const float w = std::min(396.f, window.w - 24), h = 324 + (sounds() > 0 ? 37 * sounds() : 8) + (m.progress ? 18 : 0);
        const Rect  sheet{ std::floor((window.w - w) / 2), std::floor((window.h - h) / 2), w, h };
        ui.canvas().fill(ui.bounds(), p.scrim, kRadius);
        pane(ui, sheet, kRadius, [&] { draw_export(ui, sheet.inset(14, 0)); });
        if (size_menu) draw_sizes(ui);
        if (ui.touch(ui.bounds()).clicked && !m.progress) popover = Popover::none;
    }

    void draw_sizes(Ui & ui) {
        const Pixels     original = m.info().size;
        std::vector<int> edges{ 0 };
        for (const int edge : { 1080, 720, 480 })
            if (edge < std::max(original.w, original.h)) edges.push_back(edge);
        const Rect menu{ opener.right() - 218, opener.bottom() + 4, 218, 2 * kPopPad + 30 * static_cast<float>(edges.size()) };
        pane(ui, menu, kPopRadius, [&] {
            Rect in = menu.inset(kPopPad);
            for (const int edge : edges) {
                const auto        s     = ui.scope(static_cast<uint64_t>(edge));
                const Rect        line  = in.cut_top(30);
                const std::string label = size_label(original, edge);
                if (button(ui, line, label, { .radius = kRowRadius }).clicked) options.long_edge = edge, size_menu = false;
                if (edge == options.long_edge) glass::symbol(ui.canvas(), Point{ line.x + 15, line.center().y }, "checkmark", 10.92f, p.text);
                ui.canvas().text({ line.x + 28, line.y, line.w - 34, line.h }, label, kLead, p.text);
            }
        });
        if (leaves(ui, menu, opener)) size_menu = false, ui.redraw();
    }

    void draw_export(Ui & ui, Rect in) {
        const ClipInfo & info = m.info();
        Canvas &         c    = ui.canvas();
        const bool       busy = m.progress.has_value();
        in.cut_top(13);
        c.text(in.cut_top(26), "Export recording", { .size = 17, .weight = Weight::semibold }, p.text);

        in.cut_top(13);
        Rect card = in.cut_top(93);
        c.fill(card, p.card, kRowRadius);
        const Rect        first  = card.cut_top(44);
        const std::string pixels = size_label(info.size, options.long_edge);
        opener                   = first.at_right({ width(pixels, kBody) + 36, kButton }, 6);
        c.text(first.inset(12, 0), "Resolution", kLead, p.text);
        if (button(ui, opener, "Resolution", { .on = size_menu, .enabled = !busy }).clicked) size_menu = !size_menu;
        c.text({ opener.x + 8, opener.y, opener.w - 30, opener.h }, pixels, kBody, p.text, Align::right);
        glass::symbol(c, Point{ opener.right() - 12, opener.center().y }, "chevron.down", 7.7f, p.quiet);
        divider(ui, card.cut_top(1));

        c.text(card.inset(12, 0), "Quality", kLead, p.text);
        Rect bar = card.at_right({ std::min(280.f, card.w - 84), kButton }, 12);
        c.fill(bar, p.card, kButton / 2);
        bar = bar.inset(2);
        constexpr float kCount = std::size(kQualities);
        const float     room   = bar.w - 2 * (kCount - 1);
        float           all    = 0;
        for (const auto & [name, _] : kQualities) all += width(name, kSegment) + 10;
        for (const auto & [name, quality] : kQualities) {
            const auto  s  = ui.scope(name);
            const float w  = width(name, kSegment) + 10;
            const Rect  r  = bar.cut_left(all > room ? room * w / all : w + (room - all) / kCount);
            const bool  on = options.quality == quality;
            bar.cut_left(2);
            if (button(ui, r, name, { .on = on, .enabled = !busy }).clicked) options.quality = quality;
            c.text(r, name, on ? kSegment : kNote, on ? p.text : p.quiet, Align::center);
        }

        in.cut_top(12);
        card = in.cut_top(36 + (sounds() > 0 ? 37 * sounds() : 8));
        c.fill(card, p.card, kRowRadius);
        card.cut_top(8);
        card            = card.inset(12, 0);
        const Rect head = card.cut_top(28);
        c.text(head, "Audio", kLead, p.text);
        if (sounds() == 0) c.text(head, "None recorded", kLead, p.quiet, Align::right);
        std::string_view heard = "No audio";
        for (size_t i = 0; i < std::size(kSounds); ++i) {
            if (!(info.*kSounds[i].has)) continue;
            divider(ui, card.cut_top(1));
            const auto s       = ui.scope(kSounds[i].name);
            const Rect line    = card.cut_top(36);
            const int  percent = (m.edits.*kSounds[i].volume).percent;
            if (ui.touch(line, { .label = kSounds[i].name, .value = with[i] ? "1" : "0", .role = "switch", .cursor = Cursor::hand, .enabled = !busy }).clicked) with[i] = !with[i];
            c.text(line, std::format("{} · {}%", kSounds[i].name, percent), kLead, p.text);
            draw_switch(ui, line, with[i], !busy);
            if (with[i] && percent > 0) heard = i == 0 ? "Mic only" : heard == "Mic only" ? "Mic + system" : "System only";
        }

        in.cut_top(12);
        in                  = in.inset(12, 0);
        const Rect estimate = in.cut_top(21);
        c.text(estimate, "Estimated file size", kLead, p.quiet);
        c.text(estimate, estimate_label(export_bytes(info, m.edits, options)), { .size = 13, .digits = true }, p.quiet, Align::right);
        in.cut_top(2);
        c.text(in.cut_top(21), std::format("MP4 · {:.2f}s · {:.0f} fps · {}", m.edits.end - m.edits.start, info.frame_rate, heard), kNote, p.quiet);
        in.cut_top(2);
        c.text(in.cut_top(21), m.name() + ".mp4", kLead, p.text);
        if (busy) {
            in.cut_top(6);
            const Rect line = in.cut_top(12);
            c.fill({ line.x, line.y, line.w, 4 }, p.line, 2);
            c.fill({ line.x, line.y, line.w * static_cast<float>(std::max(*m.progress, 0.05)), 4 }, p.text, 2);
        }
        in.cut_top(12);

        Rect              foot  = in.cut_top(30).inset(-12, 0);
        const std::string label = busy ? std::format("Exporting {:.0f}%", *m.progress * 100) : "Export";
        const Control     no    = button(ui, foot.cut_left(width("Cancel", kBody) + 32), "Cancel", { .fill = Fill::soft });
        const Control     yes   = button(ui, foot.cut_right(width(label, kBody) + 32), label, { .fill = busy ? Fill::soft : Fill::solid, .enabled = !busy });
        c.text(no.rect, "Cancel", kBody, p.text, Align::center);
        c.text(yes.rect, label, kBody, busy ? p.text : yes.ink, Align::center);
        if (no.clicked) m.cancel_save(), popover = Popover::none;
        if (yes.clicked) save();
    }
};

// --- The editor -------------------------------------------------------------------------------------------------

RecordingEditor::RecordingEditor(SettingsStore & settings, EditorSystem system, bool windows) : settings_(settings), system_(std::move(system)), windows_(windows) {}
RecordingEditor::~RecordingEditor() = default;

bool RecordingEditor::open(const std::string & path) {
    const auto        file = file_info(path);
    const std::string kind = extension(path);
    if (!file || file->folder || file->link || (kind != "mp4" && kind != "mov" && kind != "m4v")) return false;
    if (windows_ && !window_) {
        window_        = std::make_unique<Window>(WindowOptions{ .title = "Recording", .size = kWindow, .min_size = kSmallest, .frameless = true, .clear = true, .draggable = true },
                                                  [this](Ui & ui) { draw(ui); });
        subscriptions_ = follow_theme(settings_, [this](const Theme & t) { window_->set_theme(t); }) | std::views::as_rvalue | std::ranges::to<std::vector>();
        subscriptions_.push_back(window_->closed.connect([this] { view_->close(); }));
    }
    view_ = std::make_unique<View>(*this, path);
    if (window_) window_->show();
    return true;
}
void RecordingEditor::close() {
    view_.reset();
    subscriptions_.clear();
    window_.reset();
}
void RecordingEditor::draw(Ui & ui) {
    if (view_) view_->draw(ui);
}

}  // namespace cex
