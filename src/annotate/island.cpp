#include "island.hpp"

#include "../base/cf.hpp"
#include "../ui/glass.hpp"
#include "watch.hpp"

#include <CoreGraphics/CoreGraphics.h>

// The window, the time, and the pills. The list and the editor are in island_sheets.cpp.

namespace cex::annotate {

using namespace ui;
using namespace ui::glass;
using hud::clamp01, hud::kPi, hud::kTurn, hud::smooth;

namespace {

constexpr float kWidth = 648, kTop = 34, kUnder = 52, kGap = 12;  // The window has room for the shadow of the glass.
constexpr float kRound = kPillHeight / 2, kMeter = 56.5f, kChevron = 30;
constexpr float kMotion = 18.5f, kSwap = 26;                      // The speed of the walls, and of a part that changes.
constexpr Color kNight = rgb(0x101014), kCheck = rgb(0x5ce07e);
constexpr std::string_view kSendTo = "Send to ";

float always_width(bool saved) { return width(saved ? "Always" : "Always…") + (saved ? 43 : 28); }
float undo_width() { return width("Undo") + 45; }
bool  waits(Island::Show s) { return s == Island::Show::processing || s == Island::Show::sending; }

void disc(Canvas & c, Point p, float r, Color color) { c.fill({ p.x - r, p.y - r, 2 * r, 2 * r }, color, r); }

bool press(Ui & ui, Rect r, std::string_view symbol, std::string_view label, float size, Weight weight, const ControlOptions & o, Here here = {}) {
    const Control b = control(ui, r, label, o, here);
    glass::symbol(ui.canvas(), b.rect, symbol, size, b.ink, weight);
    return b.clicked;
}
bool close_button(Ui & ui, Rect r, Here here = {}) { return press(ui, r, "xmark", "Close", 11.5f, Weight::semibold, { .low = true }, here); }

// The corners from the top left, clockwise.
Path rounded(Rect r, float a, float b, float c, float d) {
    constexpr float q = kPi / 2;
    return std::move(Path().arc({ r.x + a, r.y + a }, a, 2 * q, 3 * q).arc({ r.right() - b, r.y + b }, b, 3 * q, 4 * q)
                           .arc({ r.right() - c, r.bottom() - c }, c, 0, q).arc({ r.x + d, r.bottom() - d }, d, q, 2 * q).close());
}

// An arc that turns. Its tail is transparent.
void draw_spinner(Canvas & c, Point p, double turns) {
    CGContextRef cg = c.cg();
    if (!cg) return;
    const auto turned = c.transform(p, 1, 1, static_cast<float>(std::fmod(turns, 1)) * kTurn);
    c.stroke(Path().ellipse({ p.x - 7, p.y - 7, 14, 14 }), gray(255, 0.13f), { .width = 2 });
    CGContextSetLineWidth(cg, 2);
    CGContextSetLineCap(cg, kCGLineCapRound);
    CGContextAddArc(cg, p.x, p.y, 7, 2 / 7., 0.8 * kTurn, 0);
    CGContextReplacePathWithStrokedPath(cg);
    CGContextClip(cg);
    constexpr CGFloat kColors[] = { 1, 1, 1, 0, 1, 1, 1, 0.10, 1, 1, 1, 0.36, 1, 1, 1, 0.74, 1, 1, 1, 1, 1, 1, 1, 1 };
    const Cf<CGColorSpaceRef> space(CGColorSpaceCreateWithName(kCGColorSpaceSRGB));
    const Cf<CGGradientRef>   gradient(CGGradientCreateWithColorComponents(space.get(), kColors, nullptr, 6));
    CGContextDrawConicGradient(cg, gradient.get(), CGPointMake(p.x, p.y), 0);
}

// Text that fades at the end of the box.
void draw_tail(Canvas & c, Rect box, std::string_view text, const Font & font, Color color) {
    const float w = text_width(text, font);
    if (w <= box.w || !c.cg()) return c.text(box, text, font, color);
    const auto layer = c.alpha(1);
    const auto edge  = c.clip(box);
    c.text({ box.x, box.y, w + 1, box.h }, text, font, color);
    CGContextSetBlendMode(c.cg(), kCGBlendModeDestinationOut);
    c.fill({ box.right() - 30, box.y, 30, box.h }, Gradient{ kClear, kBlack, true });
}

}  // namespace

// --- The window --------------------------------------------------------------------------------------------------

Island::~Island() = default;

void Island::place(const Screen & screen) {
    if (window_ && screen.id == screen_.id) return;  // The next capture takes the island over.
    window_.reset(), user_.stop(), gone_.stop();
    faces_.clear();
    screen_ = screen;
    const float top = std::max(screen.visible.y, screen.frame.y + screen.notch_height) + kGap;
    frame_ = { std::round(screen.visible.center().x - kWidth / 2), top - kTop, kWidth, kTop + kPillHeight + kUnder };
}

void Island::show(State s) {
    if (s.show == Show::nothing) return leave();
    const bool same = !faces_.empty() && !leaves_ && faces_.back().state.show == s.show && faces_.back().state.text == s.text;
    if (std::exchange(leaves_, false)) gone_.stop(), faces_.clear(), window_ ? window_->set_alpha(1) : void();
    if (!same) {
        Face & f = faces_.emplace_back(std::move(s), ++last_id_);
        f.presence.value = -0.3f;  // It waits until most of the last state is gone.
        if ((f.has_picture = !f.state.picture.empty())) start(load_picture(f.id, f.state.picture));
        open(false);
        asks_ = holds_ = held_ = false;
        undo_  = std::chrono::duration<double>(f.state.undo).count(), grace_ = 25;
        copied_ = 0;
        still_ = reduce_motion();
    } else {
        faces_.back().state = std::move(s);
        if (faces_.back().state.undo == 0ms) undo_ = 0;
        if (open_ && !can_open(faces_.back().state)) open(false);
    }
    const Show now = faces_.back().state.show;
    life_ = waits(now) ? 45 : now == Show::saved ? 25 : now == Show::sent ? 4 : now == Show::error ? 6.5 : 0;
    since_.reset();
    if (!windows_) return;
    if (!window_) {
        window_ = std::make_unique<Window>(WindowOptions{ .kind = WindowOptions::Kind::panel, .title = "Annotation", .frame = frame_, .clear = true, .shadow = false,
                                                          .takes_keys = false, .above = 12, .ignores_mouse = true, .hidden_in_captures = true },
                                           [this](Ui & ui) { draw(ui); });
        window_->show(false);
        user_ = watch_user([this](const ui::Event & e) { return watch(e); });
    }
    window_->redraw();
}
void Island::show_pen(Pen::Mode mode) {
    if (std::exchange(pen_, mode) != mode && window_) window_->redraw();
}
Task<> Island::load_picture(uint64_t id, std::string path) {
    const auto gone = alive_.weak();
    co_await background();
    Image picture = Image::load(path, 240);
    co_await main_thread();
    if (gone.expired()) co_return;
    if (const auto f = std::ranges::find(faces_, id, &Face::id); f != faces_.end()) f->has_picture = static_cast<bool>(picture), f->picture = std::move(picture);
    if (window_) window_->redraw();
}

void Island::leave() {
    if (faces_.empty() || leaves_) return;
    open(false);
    leaves_ = true;
    if (!window_) return;
    window_->set_ignores_mouse(true);
    window_->set_alpha(0, 240ms);
    window_->redraw();
    gone_ = Timer::once(260ms, [this] { window_.reset(), user_.stop(), faces_.clear(); });
}
void Island::close() {
    leave();
    then_ = [this] { closed(); };
}
void Island::open(bool on) {
    if (open_ == on) return;
    open_ = on;
    icons_.clear();
    query_.clear();
    selected_ = top_ = 0, always_ = false;
    if (const State & s = faces_.back().state; s.rule) scope_ = s.rule->scope, target_ = s.rule->target;
    if (!window_) return;
    if (!on) window_->ui().focus_none();
    window_->take_keys(on);
}

bool Island::contains(Point p) const { return window_ && pill_.moved(frame_.x, frame_.y).contains(p); }

// The window takes the mouse only on the glass. A press outside of it belongs to the other app until its end.
bool Island::watch(const ui::Event & e) {
    using enum ui::Event::Kind;
    const bool over = contains(e.at);
    if (e.kind == ui::Event::Kind::key) return e.key == key::escape && open_ && (open(false), window_->redraw(), true);
    if ((e.kind == down || e.kind == right_down) && !over && open_) open(false), window_->redraw();
    if (e.kind == down) press_ = over ? Press::inside : Press::outside;
    if (e.kind == up) press_ = Press::none;
    if (press_ == Press::inside || leaves_) return false;
    window_->set_ignores_mouse(!over || press_ == Press::outside);
    if (!over && std::exchange(holds_, false)) window_->ui().set_pointer({ -1e6f, -1e6f }), window_->redraw();
    return false;
}

// The user moves the island with each part that has no control.
void Island::drag(Ui & ui) {
    using enum ui::Event::Kind;
    const ui::Event & e = ui.event();
    if (!ui.handling()) return;
    if (const bool over = pill_.contains(e.at); e.kind == move && over != holds_) holds_ = over, ui.redraw();
    if (e.kind == down && !ui.took_event() && pill_.contains(e.at)) grab_ = e.at, ui.take_event();
    if (e.kind == up) grab_.reset();
    if (e.kind != move || !grab_ || !window_) return;
    const Point  p  = screen_pointer();
    const Rect   on = screen_at(p).visible;
    const auto   within = [](float v, float low, float high) { return std::clamp(v, low, std::max(low, high)); };
    frame_.x = within(p.x - grab_->x, on.x + kGap - pill_.x, on.right() - kGap - pill_.right());
    frame_.y = within(p.y - grab_->y, on.y + 4 - pill_.y, on.bottom() - 8 - pill_.bottom());
    window_->set_frame(frame_);
}

// The window is as large as the open sheet needs. It becomes small again with the next capture.
void Island::fit_window() {
    if (!window_) return;
    const float need = kTop + pill_.h + (open_ ? sheet_height(faces_.back().state) + kPillHeight - pill_.h : 0) + kUnder;
    const float low  = screen_.visible.bottom() - 8 - (need - kUnder);
    if (need <= frame_.h && (!open_ || frame_.y <= low)) return;
    frame_.h = std::max(frame_.h, need);
    if (open_) frame_.y = std::max(std::min(frame_.y, low), screen_.visible.y + 4 - kTop);
    on_main([this, keep = alive_.weak()] {
        if (!keep.expired() && window_) window_->set_frame(frame_);
    });
}

// --- The time ----------------------------------------------------------------------------------------------------

// Runs one time for each frame. The pointer and an open sheet stop the clock of the state.
void Island::keep_time(Ui & ui) {
    const double before = std::exchange(now_, ui.time()), dt = since_ ? now_ - before : 0;
    const bool   held = holds_ || open_, was_held = std::exchange(held_, held), rings = undo_ > 0;
    if (rings) (held && grace_ > 0 ? grace_ : undo_) -= dt;  // The pointer gives 25 seconds more.
    if (rings && undo_ <= 0) life_ = faces_.back().state.rule ? 4 : 1.5;
    if (!since_ || held || was_held || rings) since_ = now_;
    if (undo_ > 0) ui.frame_after(held && grace_ > 0 ? std::chrono::milliseconds(static_cast<int>(grace_ * 1000) + 1) : 33ms);
    else if (life_ > 0 && !held && !leaves_) {
        if (const double left = *since_ + life_ - now_; left > 0) ui.frame_after(std::chrono::milliseconds(static_cast<int>(left * 1000) + 1));
        else if (asks_) asks_ = false, life_ = 0;
        else close();
    }
    const float step = std::min(static_cast<float>(dt), 1 / 30.f);
    for (Face & f : faces_) {
        const bool now = f.id == last_id_;
        if (f.presence.step(now ? 1 : 0, now ? 24 : 36, step)) ui.frame_after(0ms);
        const Parts p = measure(f);
        f.width = 2 * std::ceil((p.lead + p.text + p.gap + p.right) / 2 - 0.001f);
        if (now && open_) f.width = std::max(f.width, std::min(f.state.show == Show::saved ? 400.f : 320.f, room()));
        if (f.wide.value == 0) f.wide.value = f.width;
        if (f.wide.step(f.width, still_ ? 1e3f : kMotion, step)) ui.frame_after(0ms);
    }
    std::erase_if(faces_, [&](const Face & f) { return f.id != last_id_ && f.presence.value < 0.01f; });
}

Island::Parts Island::measure(const Face & f) const {
    const State & s    = f.state;
    const float   most = std::min(s.show == Show::saved ? 560.f : 520.f, room()), cross = kButton + kPopPad;
    Parts         p;
    if (s.show == Show::recording) {
        p.text  = std::max(width("0:00", kClock), width(clock(elapsed()), kClock)) + 11 + kMeter;
        p.gap   = 14;
        p.right = asks_ ? width("Discard") + width("Keep") + 56 + 2 * kPopPad : 3 * (kButton + kPopPad);
    } else if (s.show == Show::saved) {
        const bool        list = !s.sessions.empty();
        const std::string said = f.has_picture && s.text == "Saved" ? "" : s.text;
        p.lead  = f.has_picture ? 67 : 18;
        p.gap   = said.empty() ? 1 : 12;
        p.right = cross + kPopPad + (list ? kButton + kPopPad + 25 + width(kSendTo, kLead) + std::min(width(s.sessions[0].name(), kStrong), 190.f) + kChevron
                                : 46 + width("Copy") + (s.detail.empty() ? 0 : 12 + std::min(width(s.detail, kSmall), 180.f)));
        p.text  = said.empty() ? 0 : std::max(std::min({ width(said, kLead), 148.f, most - p.lead - p.gap - p.right }), 24.f);
    } else {
        const bool chips = s.rule || undo_ > 0;
        if (chips || s.show == Show::error) p.gap = chips ? 14 : 8, p.right = cross + (s.rule ? always_width(s.rule->saved) + kPopPad : 0) + (undo_ > 0 ? undo_width() + kPopPad : 0);
        p.text = std::min(width(s.text), most - p.lead - p.gap - p.right);
    }
    return p;
}

// --- The pills ---------------------------------------------------------------------------------------------------

void Island::draw(Ui & ui) {
    if (leaves_ && !window_) faces_.clear();  // Only a window can fade.
    if (faces_.empty()) return;
    if (!ui.drawing() && !ui.handling()) keep_time(ui);
    const Face & last = faces_.back();
    const float  w = ui.animate(last.width * (leaves_ ? 0.62f : 1), still_ ? 1e3f : kMotion), h = ui.animate(kPillHeight + (open_ ? sheet_height(last.state) : 0), still_ ? 1e3f : 21);
    pill_ = { (ui.size().w - w) / 2, kTop, w, h };
    ui.glass(pill_, { .radius = kRound, .tint = fade(kSmoke, 0.5f), .clear = true, .enter = 0.86f, .flat = fade(kSmoke, 0.8f) }, [&] {
        const auto in = ui.canvas().clip(pill_, kRound);
        ui.canvas().fill(pill_, fade(kSmoke, 0.22f * smooth(0, 160, h - kPillHeight)));  // The small text of a sheet needs a dark background.
        for (Face & f : faces_) f.id == last_id_ ? ui.overlay(pill_, [&] { draw_face(ui, f, pill_, true); }) : draw_face(ui, f, pill_, false);
    });
    drag(ui);
    if (ui.drawing()) fit_window();
    if (const auto f = std::exchange(then_, {})) f();
}

// Content that comes or goes: it is blurred, transparent, and a little smaller.
void Island::dissolve(Ui & ui, Rect r, Point middle, float q, float scale, const Fn<void()> & body) {
    const float k    = still_ ? 1 : scale * (0.88f + 0.12f * q);
    const auto  size = ui.canvas().transform(middle, k, k);
    ui.canvas().soften(r, still_ || q >= 1 ? 0 : 12 * std::pow(1 - q, 1.35f), std::pow(q, 1.2f), body);
}
// A part that comes or goes while the rest of the pill stays. A part that goes gets no clicks.
void Island::part(Ui & ui, Rect r, bool on, const Fn<void()> & body, Here here) {
    if (const float q = clamp01(ui.animate(on, kSwap, here)); q > 0.01f) dissolve(ui, r, r.center(), q, 1, [&] { on ? ui.overlay(r, body) : body(); });
}

// A new state is in the middle of the pill at its own width, while the walls still move. A change of the state moves its parts.
void Island::draw_face(Ui & ui, Face & f, Rect pill, bool now) {
    const float q = clamp01(f.presence.value);
    if (q < 0.01f) return;
    const auto  own  = ui.scope(f.id);
    const float wide = f.wide.value;
    const Point middle{ pill.center().x, pill.y + kRound };
    const Rect  bar{ middle.x - wide / 2, pill.y, wide, kPillHeight }, sheet{ bar.x, bar.bottom(), wide, pill.h - kPillHeight };
    dissolve(ui, { bar.x, bar.y, wide, pill.h }, middle, q, std::min(pill.w / wide, 1.f), [&] {
        f.state.show == Show::recording ? draw_recording(ui, bar) : f.state.show == Show::saved ? draw_saved(ui, f, bar, pill.h) : draw_message(ui, f, bar);
        if (sheet.h > 0.5f && can_open(f.state)) part(ui, sheet, now && open_, [&] { f.state.show == Show::saved ? draw_list(ui, f.state, sheet) : draw_editor(ui, f.state, sheet); });
    });
    if (now && q < 0.5f) ui.overlay(pill, [] {});  // Too early for a click.
}

void Island::draw_recording(Ui & ui, Rect bar) {
    Canvas &          c    = ui.canvas();
    const std::string time = clock(elapsed());
    const float       mid  = bar.center().y, digits = std::max(width("0:00", kClock), width(time, kClock));
    Rect              rest = bar.inset(kPopPad);
    {
        const Rect  voice{ bar.x, bar.y, 40 + digits + 11 + kMeter, bar.h };
        const auto  a     = ui.area(voice);
        const Point orb{ bar.x + kRound, mid };
        const float level = meter_.level(), beat = still_ ? 1 : 0.5f + 0.5f * std::cos(static_cast<float>(std::fmod(ui.time() / 1.9, 1)) * kTurn);
        if (!ui.drawing() && !ui.handling()) ui.frame_after(meter_.step(ui.time() - std::exchange(metered_, ui.time())) ? 0ms : 66ms);
        disc(c, orb, 7 + 4 * level, fade(kRed, 0.16f + 0.18f * level));
        disc(c, orb, 4.5f, fade(kRed, 0.70f + 0.30f * std::max(beat, level)));
        c.text({ bar.x + 40, bar.y, digits + 1, bar.h }, time, kClock, gray(255, kInk));
        ui.touch(voice, { .label = "Recording", .value = time, .role = "text", .enabled = false });  // Only for VoiceOver, here and below.
        meter_.draw(c, { bar.x + 51 + digits, mid - 12, kMeter, 24 }, { .bars = 13, .still = still_ });
    }
    part(ui, rest, !asks_, [&, r = rest] mutable {
        if (press(ui, r.cut_right(kButton), "xmark", "Discard Recording", 11.5f, Weight::semibold, { .low = true })) asks_ = true, life_ = 4, since_.reset();
        r.cut_right(kPopPad);
        const Control done = control(ui, r.cut_right(kButton), "Finish", { .fill = Fill::stop });
        glass::symbol(c, done.rect, "stop.fill", 12, kWhite);
        if (done.clicked) then_ = [this] { stop(); };
        r.cut_right(kPopPad);
        draw_pen(ui, r.cut_right(kButton));
    });
    part(ui, rest, asks_, [&, r = rest] mutable {
        const Control keep = control(ui, r.cut_right(width("Keep") + 28), "Keep", { .fill = Fill::soft });
        r.cut_right(kPopPad);
        const Control lose = control(ui, r.cut_right(width("Discard") + 28), "Discard", { .fill = Fill::stop });
        c.text(keep.rect, "Keep", kBody, keep.ink, Align::center);
        c.text(lose.rect, "Discard", kBody, lose.ink, Align::center);
        if (keep.clicked) asks_ = false, life_ = 0;
        if (lose.clicked) then_ = [this] { discard(); };
    });
}

// A key in the glass: the pen mode holds it down a little, and Shift presses it. It is red while the laser is on.
void Island::draw_pen(Ui & ui, Rect r) {
    Canvas &      c    = ui.canvas();
    const bool    on   = pen_.locked || pen_.held;
    const float   deep = ui.animate(pen_.held ? 1 : !pen_.locked ? 0 : pen_.draws ? 0.85f : 0.35f, 30), red = clamp01(ui.animate(pen_.laser, 30));
    const auto    small = c.transform(r.center(), 1 - 0.08f * deep, 1 - 0.08f * deep);
    const Control b     = control(ui, r, "Draw", { .on = on });
    const float   lit   = clamp01(ui.animate(on, 30));
    const Rect    in    = b.rect;
    if (lit > 0) {
        const auto round = c.clip(in, in.h / 2);
        c.fill(in, fade(kRed, 0.30f * lit * red));
        c.fill({ in.x, in.y, in.w, 9 }, Gradient{ gray(0, (0.08f + 0.16f * deep) * lit), gray(0, 0) });
    }
    c.border(in, { mix(gray(255, 0.20f * lit), fade(kRed, 0.34f * lit), red), 0.5f }, in.h / 2);
    glass::symbol(c, in.moved(0, 0.5f * deep), "pencil", 14, b.ink);
    if (b.clicked) then_ = [this, on = !pen_.locked] { pen(on); };
}

void Island::draw_badge(Ui & ui, const Face & f, Point p) {
    Canvas &   c = ui.canvas();
    const auto a = ui.area({ p.x - 10, p.y - 10, 20, 20 });
    if (waits(f.state.show)) {
        draw_spinner(c, p, ui.time() / 0.9);
        ui.frame_after(16ms);
    } else if (f.state.show == Show::error) {
        glass::symbol(c, Point{ p.x, p.y - 0.5f }, "exclamationmark.triangle.fill", 15.5f, kAmber);
    } else {
        const float q = still_ ? 1 : clamp01(f.presence.value);  // The check writes itself.
        disc(c, p, 9.5f * (0.62f + 0.38f * q), kGreen);
        const auto written = c.clip({ p.x - 8, p.y - 8, 16 * clamp01((q - 0.3f) / 0.7f), 16 });
        glass::symbol(c, p, "checkmark", 10, kWhite, Weight::semibold);
    }
}

void Island::draw_message(Ui & ui, const Face & f, Rect bar) {
    Canvas &      c    = ui.canvas();
    const State & s    = f.state;
    const bool    rings = undo_ > 0 && s.show == Show::sent;
    Rect          rest = bar.inset(kPopPad);
    draw_badge(ui, f, { bar.x + kRound, bar.center().y });
    if (const bool chips = s.rule || rings; chips || s.show == Show::error) {
        if (close_button(ui, rest.cut_right(kButton))) close();
        if (s.show == Show::sent) {
            const float w = undo_width(), room = ui.animate(rings ? w + kPopPad : 0, kMotion);
            const Rect  slot = rest.cut_right(room);
            part(ui, slot, rings, [&] { draw_undo(ui, { slot.right() - kPopPad - w, slot.y, w, slot.h }); });
        }
        if (s.rule) {
            rest.cut_right(kPopPad);
            const bool    saved = s.rule->saved;
            const Control b     = control(ui, rest.cut_right(always_width(saved)), "Always…", { .fill = Fill::soft, .on = open_ });
            const float   on    = clamp01(ui.animate(open_, 30));
            const Color   ink   = saved ? mix(kGreen, kCheck, on) : b.ink;
            c.border(b.rect, { fade(saved ? fade(kGreen, 0.42f) : gray(255, 0.20f), 0.72f * on), 0.5f }, kButton / 2);
            c.text(b.rect.inset(14, 0), saved ? "Always" : "Always…", kBody, ink);
            if (saved) glass::symbol(c, Point{ b.rect.x + 23.5f + width("Always"), b.rect.center().y }, "checkmark", 10.5f, ink, Weight::semibold);
            if (b.clicked) open(!open_);
        }
        rest.cut_right(chips ? 14 : 8);
    }
    // The start of the text is quiet, so the name of the session is clear.
    Rect box{ bar.x + 40, bar.y, std::max(rest.right() - bar.x - 40, 0.f) + 1, bar.h };
    ui.touch(box, { .label = s.text, .role = "text", .enabled = false });
    std::string_view text = s.text;
    for (const std::string_view lead : { "Sent to ", "Sending to " })
        if (text.starts_with(lead)) c.text(box.cut_left(text_width(lead, kLead)), lead, kLead, gray(255, 0.82f)), text.remove_prefix(lead.size());
    c.text(box, text, kBody, gray(255, kInk));
}

// The ring shows the time that is left.
void Island::draw_undo(Ui & ui, Rect r) {
    Canvas &      c    = ui.canvas();
    const Control b    = control(ui, r, "Undo", { .fill = Fill::soft });
    const Point   p{ b.rect.x + 16, b.rect.center().y };
    const double  full = std::chrono::duration<double>(faces_.back().state.undo).count();
    const float   left = full > 0 ? clamp01(static_cast<float>(undo_ / full)) : 0;
    c.stroke(Path().ellipse({ p.x - 8, p.y - 8, 16, 16 }), gray(255, 0.18f), { .width = 1.5f });
    if (left > 0.004f) c.stroke(Path().arc(p, 8, (1 - left) * kTurn - kPi / 2, 1.5f * kPi), gray(255, 0.92f), { .width = 1.5f });
    glass::symbol(c, p, "arrow.uturn.backward", 7.5f, gray(255, 0.92f), Weight::bold);
    c.text({ b.rect.x + 31, r.y, r.w - 31, r.h }, "Undo", kBody, b.ink);
    if (b.clicked) then_ = [this] { undo(); };
}

void Island::draw_saved(Ui & ui, const Face & f, Rect bar, float height) {
    Canvas &      c    = ui.canvas();
    const State & s    = f.state;
    const Parts   p    = measure(f);
    const bool    list = !s.sessions.empty();
    const auto    copy_icon = [&](Point at, Color ink, Color done_ink, float size, float done_size) {
        const float done = clamp01(ui.animate(now_ < copied_, kSwap));
        glass::symbol(c, at, "doc.on.doc", size, fade(ink, 1 - done));
        glass::symbol(c, at, "checkmark", done_size, fade(done_ink, done), Weight::semibold);
    };
    const auto copy_now = [&] { copied_ = now_ + 1.4, then_ = [this] { copy(); }; };
    if (now_ < copied_) ui.frame_after(std::chrono::milliseconds(static_cast<int>((copied_ - now_) * 1000) + 1));

    if (const float shown = clamp01(ui.animate(f.has_picture, kSwap)); shown > 0) {
        const auto  soft = c.alpha(shown);
        const Rect  r{ bar.x + kPopPad, bar.y + kPopPad, 50, kButton };
        const Path  edge = rounded(r, 16, 8, 8, 8 + 8 * clamp01(1 - (height - kPillHeight) / 60));
        const Touch t    = ui.touch(r, { .label = "Open Contact Sheet", .cursor = Cursor::hand });
        const float hover = ui.animate(t.hover, t.hover ? 52 : 26), here = clamp01(ui.animate(static_cast<bool>(f.picture), kSwap));
        c.fill(edge, gray(255, 0.12f));
        {
            const auto in = c.clip(edge);
            c.image(r, f.picture, 0, Fit::fill, here);
            c.fill(r, gray(255, 0.12f * hover));
        }
        c.stroke(rounded(r.inset(0.25f), 15.75f, 7.75f, 7.75f, 7.75f + 8 * clamp01(1 - (height - kPillHeight) / 60)), gray(255, 0.22f + 0.30f * hover), { .width = 0.5f, .round = false });
        if (t.clicked) then_ = [this] { inspect(); };
    }

    Rect rest = bar.inset(kPopPad);
    if (close_button(ui, rest.cut_right(kButton))) close();
    rest.cut_right(kPopPad);
    const float room = ui.animate(p.right - kButton - 2 * kPopPad, kMotion);
    ui.touch({ bar.x + p.lead, bar.y, std::max(p.text, 1.f), bar.h }, { .label = s.text, .value = s.detail, .role = "text", .enabled = false });
    if (p.text > 0) draw_tail(c, { bar.x + p.lead, bar.y, std::max(rest.right() - room - p.gap - bar.x - p.lead, 0.f), bar.h }, s.text, kLead, gray(255, 0.84f));
    part(ui, rest, !list, [&, r = rest] mutable {
        const Control b = control(ui, r.cut_right(46 + width("Copy")), "Copy", { .fill = Fill::solid });
        copy_icon({ b.rect.x + 20, b.rect.center().y }, b.ink, b.ink, 12.5f, 12);
        c.text({ b.rect.x + kButton, r.y, 60, r.h }, "Copy", kBody, b.ink);
        if (b.clicked) copy_now();
        r.cut_right(12);
        c.text(r.cut_right(std::min(width(s.detail, kSmall), 180.f)), s.detail, kSmall, gray(255, kInk2));
    });
    part(ui, rest, list, [&, r = rest] mutable {
        if (!list) return;  // The list went away with the sessions.
        draw_send(ui, s, r.cut_right(p.right - 2 * (kButton + kPopPad) - kPopPad));
        r.cut_right(kPopPad);
        const Control b = control(ui, r.cut_right(kButton), "Copy", { .tooltip = "Copy" });
        copy_icon(b.rect.center(), b.ink, kGreen, 13.5f, 12);
        if (b.clicked) copy_now();
    });
}

// One button with two parts: it sends to the suggestion, or it opens the list.
void Island::draw_send(Ui & ui, const State & s, Rect r) {
    Canvas &                c  = ui.canvas();
    const router::Session & to = s.sessions[0];
    Rect                    name = r;
    const Rect              more = name.cut_right(kChevron);
    const Touch             a = ui.touch(name, { .label = "Send", .cursor = Cursor::hand }), b = ui.touch(more, { .label = "Choose Session", .cursor = Cursor::hand });
    const float             down = ui.animate(a.press || b.press, a.press || b.press ? 57 : 18), turned = clamp01(ui.animate(open_, 21));
    const auto              small = c.transform(r.center(), 1 - 0.03f * down, 1 - 0.03f * down);
    const auto              half = [&](Rect side, const Touch & t, float on) {
        const float hover = std::max(ui.animate(t.hover, t.hover ? 52 : 26), on);
        const auto  in    = c.clip(side);
        c.fill(r, gray(255, 0.92f + 0.08f * hover - 0.16f * (t.press ? down : 0)), kButton / 2);
        return hover;
    };
    half(name, a, 0);
    const float hover = half(more, b, 0.6f * turned);
    seam(c, more.x, r.center().y, 16, gray(0, 0.18f));
    {
        const Point p{ more.x + 14, r.center().y };
        const auto  turn = c.transform(p, 1, 1, kPi * turned);
        glass::symbol(c, p, "chevron.down", 10.5f, fade(kNight, 0.70f + 0.25f * hover), Weight::semibold);
    }
    Rect text = name.inset(14, 0);
    text.w += 4;
    c.text(text.cut_left(text_width(kSendTo, kLead)), kSendTo, kLead, fade(kNight, 0.62f));
    c.text(text, to.name(), kStrong, fade(kNight, 0.95f));
    if (a.clicked) then_ = [this, to, always = (a.mods & mod::shift) != 0 || (open_ && always_)] { send(to, always); };
    if (b.clicked) open(!open_);
}

}  // namespace cex::annotate
