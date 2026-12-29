#include "capsule.hpp"

namespace cex {
namespace {

using namespace std::chrono_literals;
using namespace ui::glass;
using hud::clamp01, hud::smooth;
using ui::Align, ui::Canvas, ui::Color, ui::fade, ui::gray, ui::Point, ui::Rect, ui::rgb, ui::Size, ui::Weight;

constexpr float kLine = 44, kHeadPad = 15, kSpace = 16, kChip = 30, kEven = 0.35f;  // `kEven`: from this presence on, a part takes clicks.
constexpr Size  kCard{ 272, 193 };
constexpr int   kBars = 11;                                  // Of the meter.
constexpr float kBarStep = 4, kMeter = kBarStep * (kBars - 1) + 2;
constexpr float kStay = 15, kGrace = 30;                     // Seconds.
constexpr auto  kCopied = 1500ms, kSteady = 33ms;
constexpr Color kPaused = rgb(0xffb545), kThem = rgb(0xa9c9ff);
constexpr std::string_view kPausedText = "Paused", kCopiedText = "Copied";

template <class... F> struct Match : F... {
    using F::operator()...;
};

float seconds(Clock::duration d) { return std::chrono::duration<float>(d).count(); }
auto  whole(Clock::duration d) { return std::chrono::ceil<std::chrono::milliseconds>(d); }
float even(float v) { return 2 * std::ceil(v / 2 - 0.001f); }  // So the middle of the capsule is on a whole point.

// The strength of the first word and of the second word while one becomes the other.
struct Words {
    float first, second;
    explicit Words(float t) : first(clamp01(1 - 2.2f * t)), second(clamp01((t - 0.42f) / 0.58f)) {}
};

}  // namespace

// --- State -------------------------------------------------------------------------------------------------------

void Capsule::show(Content content) {
    const auto title = [](const Content & c) { return std::holds_alternative<Offer>(c) ? std::get<Offer>(c).title : std::string(); };
    if (!faces_.empty() && !body_.leaves() && faces_.back().content.index() == content.index() && title(faces_.back().content) == title(content)) {
        faces_.back().content = std::move(content);
        return;
    }
    // The name of the meeting arrives, so the question comes back.
    if (now<Offer>() && !body_.leaves() && faces_.back().rules && std::holds_alternative<Offer>(content)) act_(Action::leave_rules);
    const bool goes_on = now<Ended>() && !body_.leaves();
    turn(std::move(content), false);
    pinned_ = false;
    armed_  = !inside_;  // A new content under the pointer does not open.
    copied_ = {};
    stay_   = kStay;
    last_   = now_();
    if (const auto * r = now<Recording>()) {
        you_ = call_ = {};
        if (!r->paused && !still && !goes_on) light_.launch(), breath_ = 1;
    }
    if (now<Saved>()) light_.sent();
}

void Capsule::turn(Content content, bool rules) {
    const bool comes = faces_.empty();
    faces_.push_back({ .content = std::move(content), .id = ++last_id_, .rules = rules });
    if (comes) body_.enter(size()), card_ = {}, light_ = {}, breath_ = 0;
    else body_.come_back();
}

void Capsule::hide() {
    if (faces_.empty()) return;
    body_.leave();
    dragging_ = inside_ = pinned_ = false;
}

bool Capsule::live() const {
    const auto * r = now<Recording>();
    return !body_.leaves() && (r ? !r->paused : now<Ended>() != nullptr);
}
bool Capsule::hear(float you, float call) {
    if (!live()) return false;
    const bool a = you_.feed(you), b = call_.feed(call);
    return (a || b) && !speaks_;
}

void Capsule::press(Action a) {
    if (a == Action::read_rules || a == Action::leave_rules) turn(faces_.back().content, a == Action::read_rules);
    if (!act_(a) || (a != Action::copy_text && a != Action::copy_prompt)) return;
    copied_[a == Action::copy_text] = now_() + kCopied;
    stay_ = std::max(stay_, seconds(kCopied));
}

std::string Capsule::time_of(const Recording & r) const { return duration_label(std::chrono::duration_cast<std::chrono::milliseconds>(now_() - r.since).count()); }

// --- The layout --------------------------------------------------------------------------------------------------

float Capsule::Button::width() const {
    if (round()) return kChip;
    return fill == Fill::chip ? ui::glass::width(label) + 26 : ui::glass::width(label, kStrong) + (symbol.empty() ? 28 : 48);
}
float Capsule::Line::title_width() const { return std::min(ui::glass::width(title, large), most); }
float Capsule::Line::detail_width() const { return detail.empty() ? 0 : 7 + std::min(ui::glass::width(widest.empty() ? detail : widest, small), 120.f); }
float Capsule::Line::width() const {
    float w = start + title_width() + detail_width();
    if (buttons.empty()) return even(w + start);
    for (const Button & b : buttons) w += b.width() + b.gap;
    return even(w - buttons.back().gap + kSpace + (buttons[0].round() ? 7 : 6));
}

Capsule::Line Capsule::line_of(const Face & f) const {
    static constexpr Button kClose{ "Dismiss", Action::dismiss, Fill::quiet, "xmark", 11.5f, 5 }, kRecord{ "Record", Action::record, Fill::primary };
    return std::visit(Match{
        [&](const Offer & o) {
            if (!f.rules) {
                Line b{ .most = 240, .title = o.title, .buttons = { kClose, kRecord } };
                if (!o.app.empty()) b.buttons.push_back({ "More", Action::read_rules, Fill::chip, "ellipsis", 13 });
                return b;
            }
            Line b{ .start = 42, .title = o.app };
            if (o.always) b.buttons.push_back({ "Always record", Action::always, Fill::primary });
            b.buttons.push_back({ "Don’t offer", Action::never, Fill::chip });
            return b;
        },
        [&](const Ended & e) {
            const std::string left = e.stop_at ? std::format("Stops in {} s", std::max(int(std::ceil(seconds(*e.stop_at - now_()))), 1)) : "Still recording";
            return Line{ .start = 42, .title = "Call ended", .detail = left, .widest = e.stop_at ? "Stops in 00 s" : left,
                        .buttons = { { "Stop now", Action::stop, Fill::crimson }, { "Keep recording", Action::keep, Fill::chip } } };
        },
        [](const Reminder & r) {
            Line b{ .title = r.title, .detail = r.start, .buttons = { kClose, kRecord } };
            if (r.link) b.buttons.push_back({ "Join", Action::join, Fill::chip });
            return b;
        },
        [](const Saving &) { return Line{ .start = 24, .title = "Saving transcript…", .large = kLead }; },
        [](const Saved & s) {
            return Line{ .start = 41, .title = s.title.empty() ? "Meeting" : s.title, .detail = duration_label(s.length_ms),
                        .buttons = { { "Dismiss", Action::dismiss, Fill::quiet, "xmark", 10, 5 }, { "Open in Cex", Action::open, Fill::chip, "arrow.up.forward" },
                                     { "Copy transcript", Action::copy_text, Fill::chip, "doc.on.doc" }, { "Copy prompt", Action::copy_prompt, Fill::primary, "terminal", 12.5f } },
                        .small = kClock };
        },
        [](const Recording &) { return Line{}; },
    }, f.content);
}

float Capsule::head_width(const Recording & r) const {
    const float clock = width(time_of(r), kClock);
    return clock + (r.paused ? 9 + width(kPausedText) : 10 + kMeter + (r.muted ? 20 : r.warning.empty() ? 0 : 9 + width(r.warning)));
}
Size Capsule::size() const {
    if (faces_.empty()) return {};
    if (const auto * r = now<Recording>()) return open() ? kCard : Size{ even(2 * kHeadPad + head_width(*r)), kPill };
    return { line_of(faces_.back()).width(), kLine };
}
Rect Capsule::place(ui::Ui & ui, Size s) const {
    const Rect in{ kRoom.left, kRoom.top, ui.size().w - kRoom.left - kRoom.right, ui.size().h - kRoom.top - kRoom.bottom };
    return { right() ? in.right() - s.w : in.x, bottom() ? in.bottom() - s.h : in.y, s.w, s.h };
}

// --- The time ----------------------------------------------------------------------------------------------------

bool Capsule::Presence::step(bool on, bool fades, float dt) {
    if (!on) wait = kWait;
    else if (!fades && wait > 0) return wait -= dt, true;
    return Glide::step(on, fades ? hud::kFade : on ? hud::kCome : hud::kGo, dt, 0.003f);
}

// Moves everything to the next frame.
void Capsule::step(ui::Ui & ui) {
    const Time  time   = now_();
    const float waited = seconds(time - std::exchange(last_, time));
    const bool  leaves = body_.leaves();
    dt_         = frames_.step(ui.time(), moves_);
    body_.still = still;
    moving_     = body_.step(size(), dt_);
    moving_ |= card_.step(open() && !leaves, still, dt_);
    for (Face & f : faces_) moving_ |= f.presence.step(f.id == last_id_ && !leaves, still, dt_);
    std::erase_if(faces_, [this](const Face & f) { return body_.gone() || (f.id != last_id_ && f.presence.value <= 0); });
    if (faces_.empty()) return rim_.free();

    const float px = ui.canvas().scale(), rise = std::round(body_.rise.value * px) / px;
    const auto  sharp = [px](float v) { return std::round(v * px) / px; };
    pill_ = place(ui, { sharp(body_.size().w), sharp(body_.size().h) }).moved(0, bottom() ? -rise : rise);
    if (moving_) ui.frame_after(0ms);
    for (const Time t : copied_)
        if (t > time) ui.frame_after(whole(t - time));

    const auto * r     = now<Recording>();
    const auto * ended = now<Ended>();
    const bool   shows = live(), saves = !leaves && now<Saving>();
    if (!shows || (r && r->muted)) you_.feed(0);
    if (!shows) call_.feed(0);
    const bool  you = you_.step(dt_), call = call_.step(dt_);
    const float level = shows ? std::max(r && r->muted ? 0 : you_.level(), 0.86f * call_.level()) : 0;
    speaks_           = shows && (you || call);
    breath_           = !shows || still ? 0 : hud::chase(breath_, level > 0.005f, 0.10f, 2.2f, dt_);
    if (level <= 0.005f && breath_ < 0.01f) breath_ = 0;  // Now nothing moves until somebody speaks.

    using enum hud::IslandLight::Color;
    const auto color = !leaves && r && r->paused ? amber : shows || saves ? red : clear;
    const auto wait  = light_.step({ .color = color, .level = level, .breath = breath_, .runs = saves, .still = still, .calm = true }, dt_);
    const auto area  = ui.area(pill_);
    if (speaks_ || breath_ > 0 || (ended && ended->stop_at)) ui.frame_after(kSteady);
    if (wait && rim_.ready()) ui.frame_after(std::max(*wait, 16ms));
    if (r) ui.frame_after(whole(1s - (time - r->since) % 1s));
    if (now<Saved>() && !leaves) {
        if (!inside_) stay_ -= waited, ui.frame_after(kSteady);
        if (stay_ <= 0) on_main([this, alive = alive_.weak()] {
            if (!alive.expired() && stay_ <= 0 && now<Saved>()) act_(Action::dismiss);
        });
    }
}

// --- The view ----------------------------------------------------------------------------------------------------

void Capsule::draw(ui::Ui & ui) {
    const bool layout = !ui.handling() && !ui.drawing();
    if (!faces_.empty() && layout) step(ui);
    if (faces_.empty()) return;
    std::optional<Canvas::Scope> faded;
    if (!fade && alpha() < 1) faded.emplace(ui.canvas().alpha(alpha()));
    else if (fade && layout) fade(alpha());

    const float round = body_.radius(), k = body_.scale.value;
    ui.glass(pill_, hud::island_glass(round), [&] {
        Canvas & c = ui.canvas();
        rim_.draw(c, pill_, round, light_.glow());
        const auto in    = c.clip(pill_, round);
        const auto sized = c.transform({ pill_.x, pill_.y }, k, k);
        for (const Face & f : faces_) draw_face(ui, f);
        if (!body_.leaves()) ui.overlay(pill_, [&] { draw_grip(ui); });
    });
    if (layout) moves_ = ui.next_frame() && *ui.next_frame() <= 66ms, dt_ = 0;
    // An action can change the content, so it runs after the view.
    if (const auto a = std::exchange(pressed_, {})) press(*a);
}

// The user pulls the capsule with each part that has no control. A click keeps the card open, or it closes the card.
void Capsule::draw_grip(ui::Ui & ui) {
    const ui::Touch t = ui.touch(pill_, { .cursor = dragging_ ? ui::Cursor::grabbing : ui::Cursor::grab });
    // The pointer is also inside while the glass still grows to it.
    if (const bool inside = dragging_ ? inside_ : ui.hovers(pill_) || ui.hovers(place(ui, size())); std::exchange(inside_, inside) != inside) {
        if (!inside) armed_ = true;
        ui.handling() ? ui.redraw() : ui.frame_after(0ms);
    }
    if (t.dragging && ui.handling()) {
        dragging_ = true;
        if (drag) drag(t.at - t.start);
    }
    if (t.dropped) {
        dragging_ = false;
        if (drop) drop();
    } else if (t.clicked && now<Recording>()) {
        const bool was = open();
        pinned_ = !was, armed_ = !was;
        ui.redraw();
    }
}

void Capsule::draw_face(ui::Ui & ui, const Face & f) {
    const bool  is_now = f.id == last_id_ && !body_.leaves();
    const float q = clamp01(f.presence.value), card = clamp01(card_.value);
    const auto  own = ui.scope(f.id);
    Canvas &    c   = ui.canvas();
    if (q <= 0) return;
    if (const auto * r = std::get_if<Recording>(&f.content)) {
        hud::dissolve(c, pill_, pill_.center(), q, { .small = 1, .blur = 0, .still = still }, [&] { draw_head(ui, *r); });
        const Rect at{ right() ? pill_.right() - kCard.w : pill_.x, pill_.y, kCard.w, kCard.h };
        if (card > 0) hud::dissolve(c, at, at.center(), std::min(card, q), { .small = 1, .blur = 0, .still = still }, [&] { draw_card(ui, *r, at, is_now && card >= kEven); });
        return;
    }
    const Line  line = line_of(f);
    const float w    = line.width(), px = c.scale();
    const Rect  r{ std::round((pill_.center().x - w / 2) * px) / px, pill_.y, w, kLine };
    hud::content(ui, r, is_now && q >= kEven, [&] {
        hud::dissolve(c, r, { pill_.center().x, r.center().y }, q, { .fit = body_.fit(w), .blur = 0, .still = still }, [&] { draw_line(ui, f, line, r); });
    });
}

// --- The controls ------------------------------------------------------------------------------------------------

Control Capsule::control(ui::Ui & ui, Rect r, std::string_view label, Action action, const ControlOptions & o) {
    const auto    own = ui.scope(static_cast<uint64_t>(action));
    const Control k   = ui::glass::control(ui, r, copied(action) ? kCopiedText : label, o);
    if (k.touch.clicked && !k.touch.dropped) pressed_ = action;  // A swipe over a button is not a click.
    return k;
}

void Capsule::button(ui::Ui & ui, Rect r, const Button & b) {
    const auto    own  = ui.scope(static_cast<uint64_t>(b.action));
    const Control k    = control(ui, r, b.label, b.action, { .fill = b.fill, .low = b.fill == Fill::quiet });
    const float   done = swap(ui, copied(b.action)), rest = 1 - done, part = (done - 0.2f) / 0.8f;
    const Point   p    = k.rect.center();
    Canvas &      c    = ui.canvas();
    if (b.round()) {
        symbol(c, p, b.symbol, b.size, ui::fade(k.ink, rest), b.fill == Fill::quiet ? Weight::semibold : Weight::medium);
        tick(c, p, 11.5f, part, kTick);
    } else if (b.symbol.empty()) {
        c.text(k.rect, b.label, b.fill == Fill::chip ? kBody : kStrong, k.ink, Align::center);
    } else {
        const float w = width(kCopiedText, kStrong), x = p.x - (w + 18) / 2;
        symbol(c, Point{ r.x + 22, p.y }, b.symbol, b.size, ui::fade(k.ink, 0.9f * rest));
        c.text({ r.x + 35, r.y, r.w - 35, r.h }, b.label, kStrong, ui::fade(k.ink, rest));
        tick(c, { x + 6, p.y }, 11.5f, part, rgb(0x15803d));
        c.text({ x + 18, r.y, w + 1, r.h }, kCopiedText, kStrong, ui::fade(k.ink, done));
    }
}

// A switch of the card. While it is on, it is light, and it tells what the next click does.
void Capsule::tool(ui::Ui & ui, Rect r, const std::array<std::string_view, 2> & labels, const std::array<std::string_view, 2> & symbols, Action action, bool on) {
    const auto    own = ui.scope(static_cast<uint64_t>(action));
    const Control k   = control(ui, r, labels[on], action, { .fill = Fill::chip, .on = on });
    const Words   words(swap(ui, on));
    for (const bool second : { false, true }) {
        const float w = width(labels[second]), x = k.rect.center().x - (19 + w) / 2;
        const Color ink = second ? ui::fade(kNight, 0.95f * words.second) : gray(255, 0.94f * words.first);
        symbol(ui.canvas(), Point{ x + 6.5f, r.center().y }, symbols[second], 12, ink);
        ui.canvas().text({ x + 19, r.y, w + 1, r.h }, labels[second], kBody, ink);
    }
}

void Capsule::row(ui::Ui & ui, Rect r, std::string_view name, std::string_view label, Action action) {
    const auto    own  = ui.scope(static_cast<uint64_t>(action));
    const Control k    = control(ui, r, label, action, { .radius = 14 });
    const float   done = swap(ui, copied(action));
    const Point   mark{ r.x + 18, r.center().y };
    const Rect    text{ r.x + 36, r.y, r.w - 52, r.h };
    symbol(ui.canvas(), mark, name, 12.5f, ui::fade(k.ink, 0.89f * (1 - done)), Weight::regular);
    ui.canvas().text(text, label, kLead, ui::fade(k.ink, 1 - done));
    tick(ui.canvas(), mark, 11.5f, (done - 0.2f) / 0.8f, kTick);
    ui.canvas().text(text, kCopiedText, kLead, gray(255, 0.92f * done));
}

// --- The contents -----------------------------------------------------------------------------------------------

void Capsule::draw_line(ui::Ui & ui, const Face & f, const Line & line, Rect r) {
    Canvas &    c   = ui.canvas();
    const float mid = r.center().y;
    const auto  chip = [&](float x) { return Rect{ x, mid - kChip / 2, kChip, kChip }; };
    std::visit(Match{
        [&](const Offer &) {
            if (f.rules) button(ui, chip(r.x + 7), { "Back", Action::leave_rules, Fill::quiet, "chevron.left" });
            else symbol(c, Point{ r.x + 25, mid }, "video.fill", 13.5f, gray(255, 0.86f));
        },
        [&](const Reminder &) { symbol(c, Point{ r.x + 25, mid }, "calendar", 14, gray(255, 0.86f)); },
        [&](const Ended & e) { ring(c, { r.x + 23, mid }, 8, 2, e.stop_at ? seconds(*e.stop_at - now_()) / kGrace : 1, e.stop_at ? 0.94f : 0.45f); },
        [&](const Saved &) {
            badge(c, { r.x + 23, mid }, clamp01(f.presence.value), still);
            ring(c, { r.right() - 22, mid }, 11, 1.25f, stay_ / kStay, 0.50f, 0.12f);
        },
        [](const auto &) {},
    }, f.content);

    Rect text = r, free = r.inset(line.buttons.empty() ? 0 : line.buttons[0].round() ? 7 : 6, 0);
    for (const Button & b : line.buttons) {
        const Rect at = free.cut_right(b.width());
        free.cut_right(b.gap);
        button(ui, at.inset(0, (r.h - (b.fill == Fill::primary || b.fill == Fill::crimson ? kButton : kChip)) / 2), b);
    }
    text.cut_left(line.start);
    const float title = line.title_width(), detail = line.detail_width();
    ui.touch({ text.x, r.y, title + detail, r.h }, { .label = line.title, .value = line.detail, .role = "text", .enabled = false });  // Only for VoiceOver.
    if (line.buttons.empty()) return c.text(r, line.title, line.large, gray(255, kInk), Align::center);
    c.text({ text.x, r.y, title + 1, r.h }, line.title, line.large, gray(255, kInk));
    if (detail > 0) c.text({ text.x + title + 7, r.y, detail - 6, r.h }, line.detail, line.small, gray(255, f.content.index() == Content(Saved()).index() ? 0.62f : 0.70f));
}

// The time, and the voices or "Paused".
void Capsule::draw_head(ui::Ui & ui, const Recording & r) {
    Canvas &          c     = ui.canvas();
    const bool        warns = !r.warning.empty() && !r.paused && !r.muted;
    const float       mid   = pill_.y + std::min(body_.height.value / 2, kLine / 2), paused = swap(ui, r.paused), muted = swap(ui, r.muted), warned = swap(ui, warns);
    const Words       words(paused);
    const std::string time  = time_of(r);
    const float       clock = width(time, kClock), x = pill_.x + kHeadPad;
    const auto        line  = [&](float at, float w) { return Rect{ at, mid - 10, w + 1, 20 }; };
    ui.touch(line(x, head_width(r)), { .label = r.paused ? "Recording paused" : warns ? r.warning : "Recording", .value = time, .role = "text", .enabled = false });
    c.text(line(x, clock), time, kClock, gray(255, kInk - 0.24f * paused));
    c.text(line(x + clock + 9, width(kPausedText)), kPausedText, kBody, ui::fade(kPaused, words.second));
    if (words.first <= 0) return;
    draw_meter(c, { x + clock + 10, mid }, words.first, muted);
    symbol(c, Point{ x + clock + 24 + kMeter, mid }, "mic.slash.fill", 11, ui::fade(kPaused, words.first * muted));
    if (warns) c.text(line(x + clock + 19 + kMeter, width(r.warning)), r.warning, kBody, ui::fade(kPaused, words.first * warned));
}

// The user is above the line, and the call is below it.
void Capsule::draw_meter(Canvas & c, Point at, float alpha, float muted) const {
    const bool rests = still || (!speaks_ && breath_ <= 0);
    for (int i = 0; i < kBars; ++i) {
        const float x = at.x + kBarStep * static_cast<float>(i), you = you_.bar(i, kBars, rests) * (1 - muted), call = call_.bar(i, kBars, rests, 0.7f), up = 1.5f + 8 * you;
        c.fill({ x, at.y - 0.5f - up, 2, up }, gray(255, alpha * (0.34f + 0.56f * clamp01(2.4f * you - 0.2f)) * (1 - 0.62f * muted)), 1);
        c.fill({ x, at.y + 0.5f, 2, 1.5f + 8 * call }, ui::fade(kThem, alpha * (0.40f + 0.58f * clamp01(2.4f * call - 0.2f))), 1);
    }
}

void Capsule::draw_card(ui::Ui & ui, const Recording & r, Rect card, bool live) {
    Canvas &    c    = ui.canvas();
    const float head = kHeadPad + head_width(r) + 14, most = kCard.w - kSpace - head, title = std::min(width(r.title, kLead), most);
    const float shown = still ? 1 : smooth(head + 20, head + 64, body_.width.value);
    if (!r.title.empty() && most > 12) tail(c, { card.right() - kSpace - title, card.y, title, kLine }, r.title, kLead, gray(255, 0.62f * shown));

    // The glass uncovers one part after the other.
    const auto part = [&](float y, float h, float from, float to, const Fn<void(Rect)> & body) {
        const float alpha = smooth(from, to, still ? kCard.h : body_.height.value);
        const Rect  at{ card.x, card.y + y, card.w, h };
        if (alpha > 0) hud::content(ui, at, live && alpha >= kEven, [&] { c.soften(at, 0, alpha, [&] { body(at); }); });
    };
    part(kLine, 32, 44, 76, [&](Rect at) {
        Rect        line = at.inset(8, 0);
        const float w    = (line.w - 12) / 3;
        const auto  next = [&] {
            const Rect one = line.cut_left(w);
            line.cut_left(6);
            return one;
        };
        tool(ui, next(), { "Mute", "Unmute" }, { "mic.fill", "mic.slash.fill" }, Action::mute, r.muted);
        tool(ui, next(), { "Pause", "Resume" }, { "pause.fill", "play.fill" }, Action::pause, r.paused);
        const Control stop = control(ui, next(), "Stop", Action::stop, { .fill = Fill::crimson });
        const float   text = width("Stop"), x = stop.rect.center().x - (15 + text) / 2;
        c.fill({ x, at.center().y - 4.5f, 9, 9 }, gray(255, 0.98f), 2.25f);
        c.text({ x + 15, at.y, text + 1, at.h }, "Stop", kBody, gray(255, 0.94f));
    });
    part(85.5f, 0.5f, 84, 100, [&](Rect at) { c.fill(at.inset(kSpace, 0), gray(255, kHair)); });
    part(91, 32, 94, 122, [&](Rect at) { row(ui, at.inset(6, 0), "terminal", "Copy agent prompt", Action::copy_prompt); });
    part(123, 32, 126, 154, [&](Rect at) { row(ui, at.inset(6, 0), "doc.on.doc", "Copy transcript", Action::copy_text); });
    part(155, 32, 158, 186, [&](Rect at) { row(ui, at.inset(6, 0), "arrow.up.forward.square", "Open in Cex", Action::open); });
}

}  // namespace cex
