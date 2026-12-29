#include "island.hpp"

#include "../base/cf.hpp"
#include "../ui/glass.hpp"
#include "watch.hpp"

#include <CoreGraphics/CoreGraphics.h>

// The window, the time, and the pills. The list and the editor are in island_sheets.cpp.

namespace cex::annotate {

using namespace ui;
using namespace ui::glass;
using hud::clamp01, hud::kPi, hud::kTurn;

namespace {

constexpr float kWidth = 648, kTop = 34, kUnder = 52, kGap = 12;  // The window has room for the shadow of the glass.
constexpr float kRound = hud::kIslandRound, kMeter = 34, kChevron = 30, kAir = 4;
constexpr float kKeys = 3 * kButton + 2 * kPopPad + kAir;         // Draw, Finish, and Discard Recording.
constexpr hud::Swing kLand = hud::swing(0.38f, 0.30f), kDown = hud::swing(0.11f), kUp = hud::swing(0.34f, 0.42f);
constexpr Color kLaser = rgb(0xff2930), kCheck = rgb(0x5ce07e);
constexpr std::string_view kSendTo = "Send to ";

float always_width(bool saved) { return width(saved ? "Always" : "Always…") + (saved ? 43 : 28); }
float undo_width() { return width("Undo") + 45; }
float question_width() { return width("Discard") + width("Keep") + 56 + kPopPad; }
bool  waits(Island::Show s) { return s == Island::Show::processing || s == Island::Show::sending; }

// The quiet start of a message. The rest is a name.
std::string_view lead_of(std::string_view text) {
    for (const std::string_view lead : { "Sent to ", "Sending to " })
        if (text.size() > lead.size() && text.starts_with(lead)) return lead;
    return {};
}
float said_width(std::string_view text) {
    const auto lead = lead_of(text);
    return std::ceil((lead.empty() ? 0 : text_width(lead, kLead)) + width(text.substr(lead.size())));
}

bool in_round(Rect r, float radius, Point p) {
    if (!r.contains(p)) return false;
    const float x = std::max({ r.x + radius - p.x, p.x - r.right() + radius, 0.f }), y = std::max({ r.y + radius - p.y, p.y - r.bottom() + radius, 0.f });
    return x * x + y * y <= radius * radius;
}

// The controls at the right end of a pill, from the right to the left. The pointer reaches each one in half of the gap to its neighbor, and the last
// one in all of the end.
class Row {
  public:
    struct Place {
        Rect at, reach;
    };
    explicit Row(Rect r) : left_(r) {}
    Place take(float w, float gap = kPopPad) {
        const Rect at{ left_.right() - w, left_.y + kPopPad, w, kButton };
        left_.w -= w + gap;
        return { at, { at.x - kPopPad / 2, left_.y, w + kPopPad / 2 + std::exchange(end_, kPopPad / 2), left_.h } };
    }

  private:
    Rect  left_;
    float end_ = kRound;
};
Rect at_end(Rect bar, float w, float skip = 0) { return { bar.right() - kPopPad - skip - w, bar.y, w, bar.h }; }

bool close_button(Ui & ui, const Row::Place & p, std::string_view label, Here here = {}) {
    const Control b = control(ui, p.at, label, { .low = true, .reach = p.reach }, here);
    glass::symbol(ui.canvas(), b.rect, "xmark", 11.5f, b.ink, Weight::semibold);
    return b.clicked;
}
Control text_button(Ui & ui, const Row::Place & p, std::string_view label, Fill fill, Here here = {}) {
    const Control b = control(ui, p.at, label, { .fill = fill, .reach = p.reach }, here);
    ui.canvas().text(b.rect, label, kBody, b.ink, Align::center);
    return b;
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

// The two sheets become a check mark for a moment.
void draw_copy(Ui & ui, Point p, bool copied, Color ink, Color done, Here here = {}) {
    const float t = clamp01(ui.animate(copied, 26, here));
    glass::symbol(ui.canvas(), p, "doc.on.doc", 12.5f, fade(ink, clamp01(1 - 2.2f * t)));
    glass::tick(ui.canvas(), p, 12, copied ? (t - 0.2f) / 0.8f : 1, fade(done, copied ? 1 : clamp01(1.6f * t)));
}

}  // namespace

// --- The window --------------------------------------------------------------------------------------------------

Island::~Island() = default;

void Island::place(const Screen & screen) {
    if (!window_ || screen.id != screen_) {  // If not, the next capture takes the island over.
        finish();
        screen_ = screen.id, area_ = screen.visible;
        home_ = { std::round(area_.center().x), std::max(area_.y, screen.frame.y + screen.notch_height) + kGap };
        x_ = { home_.x }, y_ = { home_.y };
    }
    rim_.prepare([this] {
        if (window_) window_->redraw();
    });
}

void Island::show(State s) {
    if (s.show == Show::nothing) return leave();
    still_ = body_.still = reduce_motion();
    const bool stays = !faces_.empty() && !body_.leaves();
    if (stays && faces_.back().state.show == s.show && faces_.back().state.text == s.text) {
        Face & f = faces_.back();
        f.state  = std::move(s);
        if (f.state.undo == 0ms) f.undo = 0;
        if (!can_open(f.state)) open(false);
    } else {
        if (stays) open(false);
        const bool enters = faces_.empty();
        if (body_.leaves()) body_.come_back(), gone_.stop();
        Face & f      = faces_.emplace_back(Face{ .state = std::move(s), .id = ++last_id_, .pen = pen_ });
        f.undo        = std::chrono::duration<double>(f.state.undo).count();
        f.has_picture = !f.state.picture.empty();
        f.time        = clock(elapsed());
        f.width       = { measure(f).width() };
        if (enters) body_.enter({ f.width.value, kPillHeight }), light_ = {}, f.presence.value = still_;
        if (enters && !still_ && f.state.show == Show::recording) light_.launch();
        if (f.state.show == Show::sent) light_.sent();
        if (f.has_picture || f.state.rule) start(load(f.id, f.state.picture, f.state.rule ? f.state.rule->scopes : std::vector<router::ScopeOption>()));
        holds_ = held_ = false;
    }
    const State & now = faces_.back().state;
    life_ = waits(now.show) ? 45 : now.show == Show::saved ? 25 : now.show == Show::sent ? 4 : now.show == Show::error ? 6.5 : 0;
    since_.reset();
    if (!windows_) return;
    // The sheet has room in the window before it opens.
    tall_ = std::max(window_ ? tall_ : 0, kTop + kPillHeight + sheet_height(faces_.back()) + kUnder);
    follow();
    if (!window_) {
        window_ = std::make_unique<Window>(WindowOptions{ .kind = WindowOptions::Kind::panel, .title = "Annotation", .frame = frame_, .clear = true, .shadow = false,
                                                          .takes_keys = false, .above = kAboveMenus + 12, .ignores_mouse = true, .hidden_in_captures = true },
                                           [this](Ui & ui) { draw(ui); });
        window_->set_alpha(0);
        window_->show(false);
        deaf_ = true;
        user_ = watch_user([this](const ui::Event & e) { return watch(e); });
    }
    window_->redraw();
}
void Island::show_pen(Pen::Mode mode) {
    if (std::exchange(pen_, mode) == mode || faces_.empty()) return;
    faces_.back().pen = mode;
    if (window_) window_->redraw();
}

void Island::leave() {
    if (faces_.empty() || body_.leaves()) return;
    open(false);
    body_.leave();
    if (!still_) light_.ember();
    if (!window_) return;
    window_->set_ignores_mouse(true);
    window_->redraw();
    gone_ = Timer::once(800ms, [this] { finish(); });  // The display gives no frames while it sleeps.
}
void Island::finish() {
    window_.reset(), user_.stop(), gone_.stop(), grab_.reset();
    faces_.clear();
    rim_.free();
}
void Island::close() {
    leave();
    then_ = [this] { closed(); };
}
void Island::open(bool on) {
    Face & f = faces_.back();
    if (f.sheet.open == on) return;
    if (on) f.sheet = { .open = true, .presence = f.sheet.presence, .scope = f.state.rule ? f.state.rule->scope : 0, .target = f.state.rule ? f.state.rule->target : 0 };
    else f.sheet.open = false;
    if (!window_) return;
    if (!on) window_->ui().focus_none();
    window_->take_keys(on);
}

// Where the middle of the top edge must be, so that all of the island is on the screen.
Point Island::goal(Size s) const {
    const auto within = [](float v, float low, float high) { return std::clamp(v, low, std::max(low, high)); };
    return { within(home_.x, area_.x + kGap + s.w / 2, area_.right() - kGap - s.w / 2), within(home_.y, area_.y + 4, area_.bottom() - 8 - s.h) };
}
// The window goes with the island. A view must not move its window while it draws.
void Island::follow() {
    const Rect to{ std::round(x_.value) - kWidth / 2, std::round(y_.value) - kTop, kWidth, tall_ };
    if (std::exchange(frame_, to) == to || !window_) return;
    on_main([this, keep = alive_.weak()] {
        if (!keep.expired() && window_) window_->set_frame(frame_);
    });
}

bool Island::contains(Point p) const { return window_ && body_.alpha.value >= 0.5f && in_round(pill_.moved(frame_.x, frame_.y), body_.radius(), p); }

// The window takes the mouse only on the glass, also while the glass moves below the pointer. A press outside of it belongs to the other app until
// its end.
void Island::aim(Point p) {
    if (press_ == Press::inside || body_.leaves()) return;
    const bool over = contains(p) && press_ != Press::outside;
    if (std::exchange(deaf_, !over) != !over) window_->set_ignores_mouse(!over);
    if (std::exchange(holds_, over) != over) window_->ui().set_pointer(over ? Point{ p.x - frame_.x, p.y - frame_.y } : Point{ -1e6f, -1e6f }), window_->redraw();
}
bool Island::watch(const ui::Event & e) {
    using enum ui::Event::Kind;
    const bool is_open = !faces_.empty() && faces_.back().sheet.open, over = contains(e.at);
    if (e.kind == ui::Event::Kind::key) return e.key == key::escape && is_open && (open(false), window_->redraw(), true);
    if ((e.kind == down || e.kind == right_down) && !over && is_open) open(false), window_->redraw();
    if (e.kind == down) press_ = over ? Press::inside : Press::outside;
    if (e.kind == up) press_ = Press::none;
    aim(e.at);
    return false;
}

// The user moves the island with each part that has no control.
void Island::drag(Ui & ui) {
    using enum ui::Event::Kind;
    const ui::Event & e = ui.event();
    if (!ui.handling()) return;
    const bool over = pill_.contains(e.at);
    if (e.kind == ui::Event::Kind::move && over != holds_) holds_ = over, ui.redraw();
    if (e.kind == up) grab_.reset();
    if (!window_) return;
    const Point p = screen_pointer();
    if (e.kind == down && !ui.took_event() && over) grab_ = Point{ p.x - x_.value, p.y - y_.value }, ui.take_event();
    if (e.kind != ui::Event::Kind::move || !grab_) return;
    area_ = screen_at(p).visible;
    home_ = p - *grab_;
    home_ = goal(size_of(faces_.back()));
    x_ = { home_.x }, y_ = { home_.y };
    follow();
}

Task<> Island::load(uint64_t id, std::string path, std::vector<router::ScopeOption> scopes) {
    const auto gone = alive_.weak();
    co_await background();
    Image picture = path.empty() ? Image() : Image::load(path, 240);
    auto  icons   = icons_of(scopes);
    co_await main_thread();
    if (gone.expired()) co_return;
    if (const auto f = std::ranges::find(faces_, id, &Face::id); f != faces_.end()) f->has_picture = static_cast<bool>(picture), f->picture = std::move(picture), f->icons = std::move(icons);
    if (window_) window_->redraw();
}

// --- The time ----------------------------------------------------------------------------------------------------

// Runs one time for each frame. The pointer and an open sheet stop the clock of the state.
void Island::keep_time(Ui & ui) {
    const double before = std::exchange(now_, ui.time()), passed = since_ ? now_ - before : 0;
    dt_ = frames_.step(now_, moves_);
    if (Face & f = faces_.back(); !body_.leaves()) {
        const bool held = holds_ || f.sheet.open, was_held = std::exchange(held_, held), rings = f.undo > 0;
        if (rings) (held && f.grace > 0 ? f.grace : f.undo) -= passed;  // The pointer gives 25 seconds more.
        if (rings && f.undo <= 0) life_ = f.state.rule ? 4 : 1.5;
        if (!since_ || held || was_held || rings) since_ = now_;
        const auto after = [&](double seconds) { ui.frame_after(std::chrono::milliseconds(static_cast<int>(seconds * 1000) + 1)); };
        if (f.undo > 0) {
            held && f.grace > 0 ? after(f.grace) : ui.frame_after(33ms);
        } else if (life_ > 0 && !held) {
            if (const double left = *since_ + life_ - now_; left > 0) after(left);
            else if (f.asks) f.asks = false, life_ = 0;
            else close();
        }
        if (now_ < f.copied) after(f.copied - now_);
        if (f.state.show == Show::recording) {
            const bool voice = f.meter.step(passed);
            f.time = clock(elapsed());
            const auto a = ui.area(pill_);
            ui.frame_after(voice ? 16ms : still_ ? 250ms : 33ms);
        }
    }
    move(ui);
    if (!body_.gone()) return;
    if (!window_) return finish();
    on_main([this, keep = alive_.weak()] {  // A view must not close its window.
        if (!keep.expired() && body_.gone()) finish();
    });
}

// Moves all springs to the next frame.
void Island::move(Ui & ui) {
    const bool  leaves = body_.leaves();
    const float jump   = still_ ? 1e6f * dt_ : dt_;
    bool        moves  = false;
    for (Face & f : faces_) {
        const bool now = f.id == last_id_ && !leaves;
        moves |= f.presence.step(now || (leaves && still_ && f.id == last_id_), still_ ? hud::kFade : now ? hud::kCome : hud::kGo, dt_, 0.004f);
        moves |= f.sheet.presence.step(now && f.sheet.open, still_ ? hud::kFade : f.sheet.open ? hud::kCome : hud::kGo, dt_, 0.004f);
        moves |= f.badge.step(1, kLand, jump, 0.004f);
        if (!now) continue;
        const float to = size_of(f).w;
        if (f.sheet.open) f.sheet.width = to;
        moves |= f.width.step(to, hud::kWalls, jump, 0.04f);
    }
    std::erase_if(faces_, [&](const Face & f) { return f.id != last_id_ && (still_ || f.presence.value <= 0); });

    const Face & f    = faces_.back();
    const Size   size = size_of(f);
    moves |= body_.step(size, dt_);
    if (window_) {
        const Point to = grab_ ? home_ : goal(size);
        const bool  x = x_.step(to.x, hud::kWalls, jump, 0.04f), y = y_.step(to.y, hud::kWalls, jump, 0.04f);
        moves |= x || y;
        follow();
        window_->set_alpha(body_.alpha.value);
        aim(screen_pointer());
    }
    // The glass is on whole pixels, so its content is sharp while the walls move. The middle stays at its place.
    const float px = ui.canvas().scale(), k = body_.scale.value;
    const auto  whole = [px](float v) { return std::round(v * px) / px; };
    const Size  glass{ 2 * whole(body_.size().w / 2), whole(body_.size().h) };
    pill_ = { std::round(ui.size().w / 2) - glass.w / 2, whole(kTop + body_.rise.value + (1 - k) * kRound), glass.w, glass.h };
    if (moves) ui.frame_after(0ms);

    const bool records = f.state.show == Show::recording && !leaves, works = waits(f.state.show) && !leaves;
    const auto wait    = light_.step({ .color  = f.state.show == Show::recording || waits(f.state.show) || (leaves && !still_) ? hud::IslandLight::Color::red : hud::IslandLight::Color::clear,
                                       .level  = records ? f.meter.level() : 0,
                                       .breath = records ? 1.f : 0.f,
                                       .runs   = works,
                                       .still  = still_ },
                                     dt_);
    if (const auto a = ui.area(pill_); wait && rim_.ready()) ui.frame_after(std::max(*wait, 16ms));
}

bool Island::spins(const State & s) const { return waits(s.show) && (still_ || !rim_.ready()); }

Island::Parts Island::measure(const Face & f) const {
    const State & s    = f.state;
    const float   most = std::min(s.show == Show::saved ? 560.f : 520.f, room()), cross = kButton + kPopPad;
    Parts         p;
    if (s.show == Show::recording) {
        p = { .lead = 21, .text = std::max(width("0:00", kClock), width(f.time, kClock)) + 11 + kMeter, .gap = 14, .right = (f.asks ? question_width() : kKeys) + kPopPad };
    } else if (s.show == Show::saved) {
        const bool        list = !s.sessions.empty();
        const std::string said = f.has_picture && s.text == "Saved" ? "" : s.text;  // The picture tells it.
        p.lead  = f.has_picture ? 64 : 18;
        p.gap   = said.empty() ? 1 : 12;
        p.right = cross + kPopPad + (list ? kButton + kPopPad + 25 + width(kSendTo, kLead) + std::min(width(s.sessions[0].name(), kStrong), 190.f) + kChevron
                                          : 46 + width("Copy") + (s.detail.empty() ? 0 : 12 + std::min(width(s.detail, kSmall), 180.f)));
        p.text  = said.empty() ? 0 : std::max(std::min({ width(said, kLead), 148.f, most - p.lead - p.gap - p.right }), 24.f);
    } else if (waits(s.show) && !spins(s)) {
        p = { .lead = 24, .text = std::min(said_width(s.text), most - 48), .gap = 24 };  // The light tells that the island works.
    } else {
        const bool chips = s.rule || f.undo > 0;
        if (chips || s.show == Show::error) p.gap = chips ? 14 : 8, p.right = cross + (s.rule ? always_width(s.rule->saved) + kPopPad : 0) + (f.undo > 0 ? undo_width() + kPopPad : 0);
        p.text = std::max(std::min(said_width(s.text), most - p.lead - p.gap - p.right), 0.f);
    }
    return p;
}
Size Island::size_of(const Face & f) const {
    const float w = measure(f).width();
    if (!f.sheet.open) return { w, kPillHeight };
    return { std::max(w, std::min(f.state.show == Show::saved ? 400.f : 320.f, room())), kPillHeight + sheet_height(f) };
}

// --- The pills ---------------------------------------------------------------------------------------------------

void Island::draw(Ui & ui) {
    const bool layout = !ui.drawing() && !ui.handling();
    if (!faces_.empty() && layout) keep_time(ui);
    if (!faces_.empty()) {
        const float round = body_.radius();
        std::optional<Canvas::Scope> faded;  // A picture of the view has no window that fades.
        if (!window_ && body_.alpha.value < 1) faded.emplace(ui.canvas().alpha(body_.alpha.value));
        ui.glass(pill_, hud::island_glass(round), [&] {
            Canvas & c = ui.canvas();
            rim_.draw(c, pill_, round, light_.glow());
            const auto in    = c.clip(pill_, round);
            const auto sized = c.transform({ pill_.center().x, pill_.y }, body_.scale.value, body_.scale.value);
            for (Face & f : faces_) draw_face(ui, f);
        });
        drag(ui);
    }
    if (layout) moves_ = ui.next_frame() && *ui.next_frame() <= 66ms, dt_ = 0;
    if (const auto f = std::exchange(then_, {})) f();
}

// A part at the right end of a pill that comes or goes while the rest stays. A part that goes gets no clicks, and it keeps its place while the walls move.
void Island::part(Ui & ui, Rect r, bool on, const Fn<void(Rect)> & body, Here here) {
    const float q      = still_ && !on ? 0 : clamp01(hud::glide(ui, on, still_ ? hud::kFade : on ? hud::kCome : hud::kGo, dt_, here));
    const float middle = pill_.center().x;
    float &     place  = ui.state<float>(here);
    if (on) place = r.x - middle;
    if (q <= 0) return;
    r.x = middle + place;
    hud::content(ui, r, live_ && on && q >= 0.5f, [&] { hud::dissolve(ui.canvas(), r, r.center(), q, { .still = still_ }, [&] { body(r); }); });
}

// A state is in the middle of the pill at its own width, while the walls still move. If it changes, its parts move together with the walls.
void Island::draw_face(Ui & ui, Face & f) {
    const bool  now = f.id == last_id_ && !body_.leaves(), rests = now && f.presence.value == 1 && f.presence.velocity == 0;
    const auto  own = ui.scope(f.id);
    const float q = clamp01(f.presence.value), x = pill_.center().x;
    const Rect  bar{ x - f.width.value / 2, pill_.y, f.width.value, kPillHeight };
    draw_sheet(ui, f, now);
    if (q <= 0) return;
    live_ = now && q >= 0.5f;  // It can be too early for a click, or too late.
    hud::content(ui, bar, live_, [&] {
        hud::dissolve(ui.canvas(), bar, { x, bar.center().y }, q, { .fit = rests ? 1 : body_.fit(bar.w), .still = still_ }, [&] {
            f.state.show == Show::recording ? draw_recording(ui, f, bar) : f.state.show == Show::saved ? draw_saved(ui, f, bar) : draw_message(ui, f, bar);
        });
    });
}

// The glass uncovers the sheet like a drawer. The sheet is as tall as the glass, also while the glass springs past its size.
void Island::draw_sheet(Ui & ui, Face & f, bool now) {
    Sheet &     s = f.sheet;
    const float q = clamp01(s.presence.value), space = body_.height.value - kPillHeight;
    if (q <= 0 || !can_open(f.state)) return;
    if (s.open && now) s.tall = s.presence.value == 1 && s.presence.velocity == 0 ? space : std::max(sheet_height(f), space);
    const Rect  r{ pill_.center().x - s.width / 2, pill_.y + kPillHeight, s.width, s.tall };
    const float fit = std::min(clamp01(space / std::max(s.tall, 1.f)), body_.fit(s.width));
    hud::content(ui, r, s.open && now && q >= 0.5f, [&] {
        hud::dissolve(ui.canvas(), r, { r.center().x, r.y }, q, { .fit = std::lerp(1.f, fit, clamp01(body_.round.value)), .small = 0.955f, .still = still_ },
                      [&] { f.state.show == Show::saved ? draw_list(ui, f, r) : draw_editor(ui, f, r); });
    });
}

void Island::draw_recording(Ui & ui, Face & f, Rect bar) {
    Canvas &    c      = ui.canvas();
    const float digits = std::max(width("0:00", kClock), width(f.time, kClock));
    c.text({ bar.x + 21, bar.y, digits + 1, bar.h }, f.time, kClock, gray(255, kInk));
    f.meter.draw(c, { bar.x + 32 + digits, bar.center().y - 8, kMeter, 16 }, { .bars = 9, .width = 2, .still = still_, .quiet = true });
    ui.touch({ bar.x, bar.y, 32 + digits + kMeter, bar.h }, { .label = "Recording", .value = f.time, .role = "text", .enabled = false });  // Only for VoiceOver, here and below.
    part(ui, at_end(bar, kKeys), !f.asks, [&](Rect r) {
        Row row(r);
        if (close_button(ui, row.take(kButton, kPopPad + kAir), "Discard Recording")) f.asks = true, life_ = 4, since_.reset();
        const Row::Place finish = row.take(kButton);
        const Control    done   = control(ui, finish.at.inset(1), "Finish", { .fill = Fill::crimson, .reach = finish.reach });
        c.fill(done.rect.centered({ 9, 9 }), gray(255, 0.98f), 2.25f);
        if (done.clicked) then_ = [this] { stop(); };
        const Row::Place key = row.take(kButton);
        draw_pen(ui, f.pen, key.at.inset(1), key.reach);
    });
    part(ui, at_end(bar, question_width()), f.asks, [&](Rect r) {
        Row row(r);
        if (text_button(ui, row.take(width("Keep") + 28), "Keep", Fill::soft).clicked) f.asks = false, life_ = 0;
        if (text_button(ui, row.take(width("Discard") + 28), "Discard", Fill::stop).clicked) then_ = [this] { discard(); };
    });
}

// A key in the glass. It is lit while the pen draws, and red while the pen is a laser. The pen mode holds it down a little, and a stroke presses it.
void Island::draw_pen(Ui & ui, const Pen::Mode & mode, Rect r, Rect reach) {
    Canvas &    c    = ui.canvas();
    const bool  now  = mode.held || mode.draws, lit = mode.locked || now;
    const float to   = mode.locked ? (now ? 0.85f : 0.35f) : lit ? 1.f : 0.f;
    float &     from = ui.state<float>();
    const float deep = hud::glide(ui, to, to >= from ? kDown : kUp, still_ ? 1e6f * dt_ : dt_);
    from             = deep;
    const float on = clamp01(ui.animate(lit, lit ? 57 : 26)), red = on * clamp01(ui.animate(lit && mode.laser, mode.laser ? 52 : 26)), k = 1 - 0.08f * deep;
    const auto  small = c.transform(r.center(), k, k);
    if (red > 0) c.fill(Path().ellipse(r.inset(-3)), fade(kLaser, 0.06f * red));
    const Control b = control(ui, r, "Draw", { .fill = Fill::chip, .on = lit, .reach = reach });
    if (red > 0) c.border(b.rect, { fade(kLaser, red), 1.5f }, b.rect.h / 2);
    glass::symbol(c, b.rect, "pencil", 14, mix(b.ink, fade(rgb(0xe0141c), on), red), red > 0.5f ? Weight::semibold : Weight::medium);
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
        glass::badge(c, p, f.badge.value, still_);
    }
}

void Island::draw_message(Ui & ui, Face & f, Rect bar) {
    Canvas &      c = ui.canvas();
    const State & s = f.state;
    const Parts   p = measure(f);
    if (p.lead == 40) draw_badge(ui, f, { bar.x + kRound, bar.center().y });
    if (const bool chips = p.right > 0 && s.show != Show::error; p.right > 0) {
        Row row(at_end(bar, bar.w));
        if (close_button(ui, row.take(kButton), "Close")) close();
        if (chips) {
            const float w = undo_width(), space = wall(ui, f.undo > 0 ? w + kPopPad : 0);
            part(ui, at_end(bar, w, kButton + kPopPad), f.undo > 0, [&](Rect r) { draw_undo(ui, f, r); });
            if (s.rule) draw_always(ui, f, at_end(bar, wall(ui, always_width(s.rule->saved)), kButton + kPopPad + space));
        }
    }
    // The start of the text is quiet, so the name of the session is clear.
    Rect box{ p.lead == 40 ? bar.x + p.lead : bar.center().x - p.text / 2, bar.y, p.text + 1, bar.h };
    ui.touch(box, { .label = s.text, .role = "text", .enabled = false });
    const std::string_view lead = lead_of(s.text);
    if (!lead.empty()) c.text(box.cut_left(text_width(lead, kLead)), lead, kLead, gray(255, 0.82f));
    c.text(box, std::string_view(s.text).substr(lead.size()), kBody, gray(255, kInk));
}

// The word stays at its place. "…" gives way to a check mark, and the button is lit while its editor is open.
void Island::draw_always(Ui & ui, const Face & f, Rect r) {
    Canvas &      c = ui.canvas();
    const Control b = control(ui, r.inset(0, kPopPad), "Always…", { .fill = Fill::soft, .reach = r.inset(-kPopPad / 2, 0) });
    const float   done = clamp01(ui.animate(f.state.rule->saved, 26)), lit = 0.72f * clamp01(f.sheet.presence.value), word = text_width("Always", kBody), x = b.rect.x + 14;
    const Color   ink = mix(gray(255, 0.90f + 0.08f * lit), lit > 0 ? kCheck : kGreen, done);
    c.fill(b.rect, gray(255, 0.18f * lit * (1 - 0.35f * done)), kButton / 2);
    c.border(b.rect, { mix(gray(255, 0.20f * lit), fade(kGreen, 0.42f * lit), done), 0.5f }, kButton / 2);
    c.text({ x, r.y, word + 1, r.h }, "Always", kBody, ink);
    c.text({ x + word, r.y, 20, r.h }, "…", kBody, fade(ink, clamp01(1 - 1.8f * done)));
    glass::tick(c, { x + width("Always") + 9.5f, r.center().y }, 10.5f, (done - 0.2f) / 0.8f, ink);
    if (b.clicked) open(!f.sheet.open);
}

// The ring shows the time that is left.
void Island::draw_undo(Ui & ui, const Face & f, Rect r) {
    Canvas &      c    = ui.canvas();
    const Control b    = control(ui, r.inset(0, kPopPad), "Undo", { .fill = Fill::soft, .reach = r.inset(-kPopPad / 2, 0) });
    const Point   p{ b.rect.x + 16, b.rect.center().y };
    const double  full = std::chrono::duration<double>(f.state.undo).count();
    glass::ring(c, p, 8, 1.5f, full > 0 ? clamp01(static_cast<float>(f.undo / full)) : 0);
    glass::symbol(c, p, "arrow.uturn.backward", 7.5f, gray(255, 0.92f), Weight::bold);
    c.text({ b.rect.x + 31, r.y, r.w - 31, r.h }, "Undo", kBody, b.ink);
    if (b.clicked) then_ = [this] { undo(); };
}

void Island::draw_saved(Ui & ui, Face & f, Rect bar) {
    Canvas &      c    = ui.canvas();
    const State & s    = f.state;
    const Parts   p    = measure(f);
    const bool    list = !s.sessions.empty();
    const auto    copy_now = [&] { f.copied = now_ + 1.4, then_ = [this] { copy(); }; };
    if (const float shown = clamp01(ui.animate(f.has_picture, 26)); shown > 0) c.soften(bar, 0, shown, [&] { draw_picture(ui, f, bar); });
    const float right = wall(ui, p.right);
    ui.touch({ bar.x + p.lead, bar.y, std::max(p.text, 1.f), bar.h }, { .label = s.text, .value = s.detail, .role = "text", .enabled = false });
    if (p.text > 0) glass::tail(c, { bar.x + p.lead, bar.y, std::max(bar.w - right - p.gap - p.lead, p.text), bar.h }, s.text, kLead, gray(255, 0.84f));
    if (close_button(ui, Row(at_end(bar, bar.w)).take(kButton), "Close")) close();

    constexpr float kSkip = kButton + kPopPad;  // Of the button above.
    const float     named = 46 + width("Copy"), about = s.detail.empty() ? 0 : 12 + std::min(width(s.detail, kSmall), 180.f);
    part(ui, at_end(bar, named + about, kSkip), !list, [&](Rect r) {
        const Rect    at = r.cut_right(named);
        const Control b  = control(ui, at.inset(0, kPopPad), "Copy", { .fill = Fill::solid, .reach = at.inset(-kPopPad / 2, 0) });
        draw_copy(ui, { b.rect.x + 20, b.rect.center().y }, now_ < f.copied, b.ink, b.ink);
        c.text({ b.rect.x + kButton, at.y, 60, at.h }, "Copy", kBody, b.ink);
        if (b.clicked) copy_now();
        c.text({ r.x, r.y, std::max(r.w - 12, 0.f), r.h }, s.detail, kSmall, gray(255, kInk2));
    });
    part(ui, at_end(bar, p.right - kSkip - kPopPad, kSkip), list, [&](Rect r) {
        if (!list) return;  // The list went away with the sessions.
        const Rect at = r.cut_left(kButton);
        const Control b = control(ui, at.inset(1, kPopPad + 1), "Copy", { .fill = Fill::chip, .tooltip = "Copy", .reach = at.inset(-kPopPad / 2, 0) });
        draw_copy(ui, b.rect.center(), now_ < f.copied, b.ink, kGreen);
        if (b.clicked) copy_now();
        r.cut_left(kPopPad);
        draw_send(ui, f, r.inset(0, kPopPad));
    });
}

void Island::draw_picture(Ui & ui, const Face & f, Rect bar) {
    Canvas &    c = ui.canvas();
    const Rect  r{ bar.x + 11, bar.center().y - 14, 44, 28 };
    const Touch t = ui.touch({ bar.x, bar.y, 58, bar.h }, { .label = "Open Contact Sheet", .cursor = Cursor::hand });
    const float hover = ui.animate(t.hover, t.hover ? 52 : 26), here = clamp01(ui.animate(static_cast<bool>(f.picture), 26));
    c.fill(r, gray(255, kHair), 7);
    c.image(r, f.picture, 7, Fit::fill, here);
    c.fill(r, gray(255, 0.12f * hover * here), 7);
    c.border(r, { gray(255, 0.30f + 0.30f * hover), 0.5f }, 7);
    if (t.clicked) then_ = [this] { inspect(); };
}

// One button with two parts: it sends to the suggestion, or it opens the list.
void Island::draw_send(Ui & ui, const Face & f, Rect r) {
    Canvas &                c  = ui.canvas();
    const router::Session & to = f.state.sessions[0];
    Rect                    name = r;
    const Rect              more = name.cut_right(kChevron);
    const Touch             a = ui.touch({ name.x - kPopPad / 2, r.y - kPopPad, name.w + kPopPad / 2, kPillHeight }, { .label = "Send", .cursor = Cursor::hand }),
                            b = ui.touch({ more.x, r.y - kPopPad, more.w + kPopPad / 2, kPillHeight }, { .label = "Choose Session", .cursor = Cursor::hand });
    const float             down = ui.animate(a.press || b.press, a.press || b.press ? 57 : 18), turned = clamp01(ui.animate(f.sheet.open, 21));
    const auto              small = c.transform(r.center(), 1 - 0.03f * down, 1 - 0.03f * down);
    const auto              half = [&](Rect side, const Touch & t, float on) {
        const float hover = std::max(ui.animate(t.hover, t.hover ? 52 : 26), on);
        const auto  in    = c.clip(side);
        c.fill(r, rgb(0xf8f7f5, 0.95f + 0.05f * hover - 0.14f * (t.press ? down : 0)), kButton / 2);
        return hover;
    };
    half(name, a, 0);
    const float hover = half(more, b, 0.6f * turned);
    seam(c, more.x, r.center().y, 16, gray(0, 0.16f));
    {
        const Point p{ more.x + 14, r.center().y };
        const auto  turn = c.transform(p, 1, 1, kPi * turned);
        glass::symbol(c, p, "chevron.down", 10.5f, fade(kNight, 0.70f + 0.25f * hover), Weight::semibold);
    }
    Rect text = name.inset(14, 0);
    text.w += 4;
    c.text(text.cut_left(text_width(kSendTo, kLead)), kSendTo, kLead, fade(kNight, 0.62f));
    c.text(text, to.name(), kStrong, fade(kNight, 0.95f));
    if (a.clicked) then_ = [this, to, always = (a.mods & mod::shift) != 0 || (f.sheet.open && f.sheet.always)] { send(to, always); };
    if (b.clicked) open(!f.sheet.open);
}

}  // namespace cex::annotate
