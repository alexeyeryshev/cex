#include "capsule.hpp"

#include "../base/text.hpp"
#include "../meetings/format.hpp"

namespace cex {
namespace {

using namespace std::chrono_literals;
using hud::kPi, hud::kTurn, hud::smooth;
using ui::Color, ui::fade, ui::Font, ui::Rect, ui::Size, ui::Theme, ui::Weight;

constexpr float kRadius = 10.75f, kPad = 6, kRow = 32, kRowGap = 2, kHeader = 36, kBanner = 44, kPanel = 252, kSavedHeader = 42;
constexpr float kStay = 15;                             // Seconds.
constexpr auto  kCopied = 1500ms, kStopTime = 30'000ms;
constexpr Color kPearl = ui::rgb(0xdbd4c4), kLight = ui::rgb(0xf2f7ff);
constexpr Font  kTitle{ .size = 13, .weight = Weight::medium }, kPlain{ .size = 13 }, kDetail{ .size = 11 };
constexpr Font  kLabel{ .size = 12.5f, .weight = Weight::medium }, kTimer{ .size = 12.5f, .digits = true };

template <class... F> struct Match : F... {
    using F::operator()...;
};

float seconds(Clock::duration d) { return std::chrono::duration<float>(d).count(); }
auto  whole(Clock::duration d) { return std::chrono::ceil<std::chrono::milliseconds>(d); }
Rect  line_at(Rect r, float x, float y, float right) { return { r.x + x, r.y + y - 10, r.w - x - right, 20 }; }  // `y` is the middle of the text.
float timer_width(std::string_view time) { return std::max(38.f, std::ceil(ui::text_width(time, kTimer)) + 2); }

// "Zoom" and "Slack Huddle" become "Zoom call ended" and "Slack call ended".
std::string ended_title(std::string_view call) {
    std::string name(trim(call));
    if (name.empty()) return "Call ended";
    for (const auto & [from, to] : { std::pair{ "Microsoft Teams", "Teams" }, { "Slack Huddle", "Slack" } })
        if (starts_ascii(name, from)) name.replace(0, std::string_view(from).size(), to);
    return name + " call ended";
}

// A line around the box. It goes away clockwise from the center of the top. `past` is 0 to 1.
void draw_ring(ui::Canvas & canvas, Rect box, float past, const Theme & t) {
    constexpr float kWidth = 1.5f, r = 7.25f;
    canvas.border(box, { t.card_rim, kWidth }, r + kWidth / 2);
    if (past >= 0.999f) return;
    const Rect  in = box.inset(kWidth / 2);
    const float length = 2 * (in.w + in.h - 4 * r) + kTurn * r;
    ui::Path    path;  // Against the clock, so that the end that moves is the end of the first dash.
    path.move({ in.center().x, in.y });
    for (float from = -kPi / 2; const ui::Point corner : { ui::Point{ in.x + r, in.y + r }, { in.x + r, in.bottom() - r }, { in.right() - r, in.bottom() - r }, { in.right() - r, in.y + r } }) {
        path.arc(corner, r, from, from - kPi / 2, false);
        from -= kPi / 2;
    }
    path.line({ in.center().x, in.y });
    canvas.stroke(path, t.text2, { .width = kWidth, .dash = { (1 - past) * length, length } });
}

}  // namespace

// --- State -------------------------------------------------------------------------------------------------------

void Capsule::show(Content content) {
    const auto * before = std::get_if<Offer>(&content_), * after = std::get_if<Offer>(&content);
    if (!on_ || content.index() != content_.index() || (before && before->title != after->title)) {
        if (std::exchange(rules_, false) && on_ && after) act_(Action::leave_rules);
        pinned_ = false;
        armed_  = !inside_;  // A new content under the pointer does not open.
        copied_ = {};
        stay_   = kStay;
        last_   = now_();
        if (!on_ || !std::holds_alternative<Recording>(content_)) wave_ = {};
    }
    on_      = true;
    content_ = std::move(content);
}

bool Capsule::hear(float level) {
    level_ = level;
    const auto * r = std::get_if<Recording>(&content_);
    return r && !r->paused && !waves_ && level >= DotWave::kSilence;
}

void Capsule::press(Action a) {
    if (a == Action::read_rules || a == Action::leave_rules) rules_ = a == Action::read_rules;
    if (!act_(a) || (a != Action::copy_text && a != Action::copy_prompt)) return;
    copied_[a == Action::copy_text] = now_() + kCopied;
    stay_ = std::max(stay_, seconds(kCopied));
}

float Capsule::Button::width(bool small) const {
    return style == Style::more ? 34 : style == Style::close ? kRow : std::ceil(ui::text_width(label, kLabel)) + (small ? 22 : 24);
}

Capsule::Banner Capsule::banner(bool rules) const {
    return std::visit(Match{
        [&](const Offer & o) {
            Banner b{ .text = 42, .title = o.title, .small = true };
            if (!rules) {
                b.buttons = { { "Record", Action::record, Style::submit }, { "Not now", Action::dismiss }, { "More", Action::read_rules, Style::more } };
            } else {
                b.title = o.app, b.detail = "Change anytime in Settings";
                if (o.always) b.buttons.push_back({ "Always record", Action::always, Style::contrast });
                b.buttons.push_back({ "Don't offer", Action::never });
                b.buttons.push_back({ "Cancel", Action::leave_rules });
            }
            const float text = std::ceil(std::max(ui::text_width(b.title, kTitle), ui::text_width(b.detail, kDetail)));
            b.width = b.text + std::clamp(text + 2, rules ? 60.f : 28.f, 280.f) + 16;
            for (const Button & x : b.buttons) b.width += x.width(true) + 8;
            return b;
        },
        [&](const Ended & e) {
            const Button keep{ "Keep recording", Action::keep }, now{ "Stop now", Action::stop, Style::contrast }, end{ "Stop & transcribe", Action::stop, Style::contrast };
            const float  width = std::max(452.f, 222 + keep.width(false) + std::max(now.width(false), end.width(false)));
            if (!e.stop_at) return Banner{ .width = width, .text = 47, .title = ended_title(e.call), .detail = "Cex is still recording.", .buttons = { end, keep } };
            const int left = std::max(int(std::ceil(seconds(*e.stop_at - now_()))), 1);
            return Banner{ .width = width, .text = 50, .title = ended_title(e.call), .detail = std::format("Recording stops in {} s", left), .buttons = { now, keep } };
        },
        [](const Reminder & r) {
            Banner b{ .width = 512, .text = 34, .title = r.title, .detail = r.start, .buttons = { { "Dismiss", Action::dismiss, Style::close }, { "Record", Action::record, Style::contrast } } };
            if (r.link) b.buttons.push_back({ "Join", Action::join });
            return b;
        },
        [](const auto &) { return Banner{}; },
    }, content_);
}

Size Capsule::size() const {
    if (std::holds_alternative<Saved>(content_)) return { kPanel, 122 };
    if (open()) return { kPanel, kHeader + 6 * kRow + 5 * kRowGap + kPad };
    if (const auto * r = std::get_if<Recording>(&content_)) return { std::min(12 + 78 + 6 + timer_width(time_of(*r)) + 16, kPanel), kHeader };
    return { banner(rules_).width, kBanner };
}
std::string Capsule::time_of(const Recording & r) const { return meeting_time(std::chrono::duration_cast<std::chrono::milliseconds>(now_() - r.since).count()); }

Rect Capsule::place(ui::Ui & ui, Size s) const {
    const Rect in{ kRoom.left, kRoom.top, ui.size().w - kRoom.left - kRoom.right, ui.size().h - kRoom.top - kRoom.bottom };
    return { right() ? in.right() - s.w : in.x, bottom() ? in.bottom() - s.h : in.y, s.w, s.h };
}
Rect Capsule::plate(const Rect & pill, const Recording & r) const {
    Rect p{ pill.x + 12, (bottom() ? pill.bottom() - kHeader : pill.y) + (kHeader - DotWave::kHeight) / 2, std::max(pill.w - 34 - timer_width(time_of(r)), 40.f), DotWave::kHeight };
    if (r.paused) p.cut_left(19.5f);  // For the two bars.
    return p;
}

// Moves everything to the next frame.
void Capsule::step(ui::Ui & ui) {
    const Time  time = now_();
    const float dt = std::clamp(static_cast<float>(ui.time() - std::exchange(drawn_, ui.time())), 0.f, 1 / 30.f), waited = seconds(time - std::exchange(last_, time));
    // The pointer is also inside while the pill still grows to it.
    const bool was_inside = inside_;
    if (!dragging_) inside_ = on_ && ui.hovers(place(ui, size_now()).unite(place(ui, size())));
    if (!inside_) armed_ = true;

    const Size to = size();
    if (presence_.value == 0 || still) w_ = { to.w }, h_ = { to.h };
    if (presence_.value == 0) page_ = { rules_ ? 1.f : 0.f };
    const float body = kTurn / (to.w * to.h >= w_.value * h_.value ? 0.28f : 0.24f);
    moving_ = false;
    for (const bool moves : { presence_.step(on_, kTurn / (still ? 0.18f : on_ ? 0.20f : 0.16f), dt), w_.step(to.w, body / 0.82f, dt), h_.step(to.h, body, dt),
                              rows_.step(open(), kTurn / (still ? 0.18f : open() ? 0.20f : 0.16f), dt), page_.step(rules_, kTurn / (still ? 0.24f : 0.30f), dt) })
        moving_ |= moves;
    if (moving_) ui.frame_after(0ms);
    for (const Time t : copied_)
        if (t > time) ui.frame_after(whole(t - time));

    if (const auto * r = std::get_if<Recording>(&content_)) {
        const Rect pill = place(ui, size_now()), wave = plate(pill, *r);
        const auto past = time - r->since;
        const auto second = std::chrono::floor<std::chrono::seconds>(past).count();
        const bool next = std::exchange(second_, second) != second;
        waves_ = wave_.step(r->paused ? 0 : level_, dt, wave.w);
        if (waves_) {
            const auto a = ui.area(next ? Rect{ pill.x, wave.y, pill.w, wave.h } : wave);
            ui.frame_after(next ? 0ms : wave_.loud() ? 16ms : 33ms);
        } else {
            ui.frame_after(whole(1s - past % 1s));
        }
    } else if (const auto * e = std::get_if<Ended>(&content_); e && e->stop_at) {
        ui.frame_after(66ms);  // The ring moves less than a pixel in this time.
    } else if (std::holds_alternative<Saved>(content_) && on_) {
        if (!was_inside) stay_ -= waited;
        if (stay_ > 0 && !inside_) ui.frame_after(66ms);
        if (stay_ <= 0) on_main([this, alive = alive_.weak()] {
            if (!alive.expired() && stay_ <= 0 && std::holds_alternative<Saved>(content_)) act_(Action::dismiss);
        });
    }
}

// --- The view ----------------------------------------------------------------------------------------------------

void Capsule::draw(ui::Ui & ui) {
    if (!ui.handling() && !ui.drawing()) step(ui);
    if (gone()) return;
    const bool  dark = std::holds_alternative<Recording>(content_) || std::holds_alternative<Saved>(content_) || ui.theme().dark;
    const Theme t = ui::make_theme(dark, false);
    const Frame f{ ui, t, dark ? ui::tint(ui::rgb(0x111114), t.card, 0.58f) : t.page, place(ui, size_now()), place(ui, size()) };
    const Rect  pill = f.pill, inner = pill.inset(1);
    auto &      canvas = ui.canvas();

    std::optional<ui::Canvas::Scope> grow, appear;
    if (presence_.value < 1) {
        const float k = still ? 1 : std::lerp(0.96f, 1.f, presence_.value);
        grow.emplace(canvas.transform({ right() ? pill.right() : pill.x, bottom() ? pill.bottom() : pill.y }, k, k));
        appear.emplace(canvas.alpha(presence_.value));
    }
    // The shadow is expensive, and the wave does not touch it.
    const auto [w, h] = ui.size();
    if (canvas.shows({ 0, 0, w, pill.y }) || canvas.shows({ 0, pill.bottom(), w, h }) || canvas.shows({ 0, 0, pill.x, h }) || canvas.shows({ pill.right(), 0, w, h })) {
        const float lift = smooth(44, 80, pill.h);
        const Rect  under = pill.inset(0.5f);  // The pill hides the edges of these boxes.
        canvas.box(under, f.body, {}, kRadius, dark ? ui::Shadow{ .color = ui::gray(0, 0.14f + 0.10f * lift), .blur = 7 + 11 * lift, .dy = 2.4f + 3.6f * lift }
                                                    : ui::Shadow{ .color = ui::gray(0, 0.10f + 0.05f * lift), .blur = 8 + 8 * lift, .dy = 2.5f + 2.5f * lift });
        canvas.box(under, f.body, {}, kRadius, { .color = ui::gray(0, dark ? 0.30f : 0.10f), .blur = 2.5f, .dy = 1 });
        if (dark) canvas.border(pill.inset(-0.5f), { ui::gray(0, 0.46f), 0.5f }, kRadius + 0.5f);  // For a bright screen.
    }
    if (dark) canvas.fill(pill, ui::Gradient{ ui::tint(f.body, kLight, 0.16f), ui::tint(f.body, kLight, 0.025f) }, kRadius);
    canvas.fill(dark ? pill.inset(0.75f) : pill, f.body, dark ? kRadius - 0.75f : kRadius);

    over_button_ = false;
    ui.clip(inner, [&] {
        std::visit([&](const auto & content) { draw(f, content); }, content_);
        // The edges that move are soft, so they do not cut the text.
        const float x = std::min({ std::abs(w_.velocity) * 0.035f, 24.f, inner.w / 2 }), y = std::min({ std::abs(h_.velocity) * 0.035f, 24.f, inner.h / 2 });
        if (x > 0.25f) canvas.fill({ right() ? inner.x : inner.right() - x, inner.y, x, inner.h }, ui::Gradient{ fade(f.body, right()), fade(f.body, !right()), true });
        if (y > 0.25f) canvas.fill({ inner.x, bottom() ? inner.y : inner.bottom() - y, inner.w, y }, ui::Gradient{ fade(f.body, bottom()), fade(f.body, !bottom()) });
    }, kRadius - 1);
    if (!dark) canvas.border(pill, { t.sheet_rim, 0.75f }, kRadius);

    if (on_ && !over_button_) {
        const ui::Touch touch = ui.touch(pill, { .cursor = dragging_ ? ui::Cursor::grabbing : ui::Cursor::grab });
        if (touch.dragging && ui.handling()) {
            dragging_ = true;
            if (drag) drag(touch.at - touch.start);
        }
        if (touch.dropped) {
            dragging_ = false;
            if (drop) drop();
        } else if (touch.clicked && std::holds_alternative<Recording>(content_)) {
            const bool was = open();
            pinned_ = !was, armed_ = !was;
            ui.redraw();
        }
    }
    // An action can change the content, so it runs after the view.
    if (const auto a = std::exchange(pressed_, {})) press(*a);
}

ui::Touch Capsule::touch(ui::Ui & ui, Rect r, std::string_view label, Action action) {
    if (!on_) return {};
    const auto      s = ui.scope(static_cast<uint64_t>(action));
    const ui::Touch t = ui.touch(r, { .label = label, .cursor = ui::Cursor::hand });
    over_button_ |= t.hover || t.press || t.dragging;
    if (t.clicked && !t.dropped) pressed_ = action;  // A swipe over a button is not a click.
    return t;
}

void Capsule::button(const Frame & f, Rect r, const Button & b, bool small) {
    const Theme &   t      = f.theme;
    const ui::Touch at     = touch(f.ui, r, b.label, b.action);
    ui::Canvas &    canvas = f.ui.canvas();
    const auto      pick   = [&](auto rest, auto hover, auto press) { return at.press ? press : at.hover ? hover : rest; };
    if (b.style == Style::close) {
        if (at.hover || at.press) canvas.fill(r, t.dark ? t.thumb : at.press ? t.button_press : t.row_hover, 8);
        return draw_glyph(canvas, r.centered({ 15, 15 }), Glyph::close, t.text2);
    }
    ui::Gradient fill;
    Color        rim = t.sheet_rim, ink = t.text;
    if (b.style == Style::submit && t.dark) {
        fill = { pick(t.knob, t.knob_off, ui::tint(t.knob_off, t.text2, 0.25f)), ui::tint(t.knob_off, t.text2, pick(0.22f, 0.34f, 0.48f)) };
        rim = fade(t.knob, 0.72f), ink = t.page;
    } else if (b.style == Style::submit) {
        fill = { ui::tint(t.text, t.text2, pick(0.32f, 0.45f, 0.f)), ui::tint(t.text, t.text2, pick(0.10f, 0.10f, 0.f)) };
        rim = t.text, ink = t.knob;
    } else if (b.style == Style::contrast) {
        const float k = t.dark ? pick(0.36f, 0.48f, 0.22f) : pick(0.28f, 0.42f, 0.12f);
        fill = t.dark ? ui::Gradient{ ui::tint(t.thumb, t.text2, k), ui::tint(t.thumb, t.text2, std::max(k - 0.2f, 0.f)) } : ui::Gradient{ ui::tint(t.text, t.text2, k), t.text };
        rim = t.dark ? ui::rgb(0xf6f2e8, 0.14f) : t.text, ink = t.knob;
    } else {
        fill.top = fill.bottom = t.dark ? pick(t.row_hover, t.button_hover, t.thumb) : pick(t.button, t.button_hover, t.button_press);
    }
    const float radius = small ? 6 : 8;
    canvas.fill(r, fill, radius);
    canvas.border(r, { rim, 0.75f }, radius);
    if (b.style != Style::more) return canvas.text(r.inset(3, 0), b.label, kLabel, ink, ui::Align::center);
    for (const float x : { -4.4f, 0.f, 4.4f }) canvas.fill(r.centered({ 2.3f, 2.3f }).moved(x, 0), fade(ink, 0.9f), 1.15f);
}

void Capsule::draw(const Frame & f, const Banner & b) {
    const float gap = b.small ? 8 : kPad, height = b.small ? 28 : kRow;
    float       x = f.full.right() - gap;
    for (const Button & one : b.buttons) {
        const float w = one.width(b.small);
        button(f, Rect{ x - w, f.pill.y, w, kBanner }.centered({ w, height }), one, b.small);
        x -= w + gap;
    }
    const Rect line = line_at(f.full, b.text, b.detail.empty() ? kBanner / 2 : 15, f.full.right() - x - gap + (b.small ? 16 : 12));
    f.ui.canvas().text(line, b.title, kTitle, f.theme.text);
    f.ui.canvas().text(line.moved(0, 15.5f), b.detail, kDetail, f.theme.text2);
}

void Capsule::draw(const Frame & f, const Offer & o) {
    // The first page fades out, and then the page with the rules fades in.
    const float split = still ? 0.5f : 0.69f, part = page_.value;
    const bool  rules = part > split;
    const float alpha = hud::clamp01(1.45f * (rules ? (part - split) / (1 - split) : (split - part) / split));
    auto &      canvas = f.ui.canvas();
    if (alpha > 0.01f) {
        const Banner b = banner(rules);
        Frame        page = f;
        page.full.w = b.width;
        if (right()) page.full.x = f.pill.right() - b.width;
        const auto a = canvas.alpha(alpha);
        f.ui.clip({ f.pill.x + 38, f.pill.y, f.pill.w - 38, f.pill.h }, [&] { draw(page, b); });
    }
    const Rect mark{ f.pill.x + 10, f.pill.y + 10, 24, 24 };
    if (!o.page && std::exchange(icon_key_, o.key) != o.key) icon_ = ui::Image::app_icon(o.key, int(24 * canvas.scale()));
    if (!o.page && icon_) canvas.image(mark, icon_);
    else draw_service(canvas, mark.inset(3), o.key + ' ' + o.app, o.page, f.theme.text2, f.body);
}

void Capsule::draw(const Frame & f, const Ended & e) {
    draw(f, banner(false));
    const Theme & t = f.theme;
    auto &        canvas = f.ui.canvas();
    if (e.stop_at) draw_ring(canvas, { f.full.x + kPad, f.full.y + kPad, kRow, kRow }, 1 - hud::clamp01(seconds(*e.stop_at - now_()) / seconds(kStopTime)), t);
    const Rect  tile = Rect{ f.full.x, f.full.y, kBanner, kBanner }.inset(e.stop_at ? 10 : 9);
    const Color fill = t.dark ? t.button_hover : t.button_on_card;
    canvas.box(tile, fill, { t.dark ? t.card_rim : t.sheet_rim, 0.75f }, e.stop_at ? 4 : 6);
    draw_service(canvas, tile.centered({ 15, 15 }), e.call, false, t.text2, fill);
}

void Capsule::draw(const Frame & f, const Reminder &) {
    draw(f, banner(false));
    f.ui.canvas().fill({ f.full.x + 16, f.full.center().y - 3, 6, 6 }, f.theme.dark ? ui::tint(f.theme.accent, f.theme.knob, 0.35f) : f.theme.accent, 3);
}

void Capsule::row(const Frame & f, Rect r, const Row & row, float alpha) {
    if (alpha <= 0.01f) return;
    const Theme &   t = f.theme;
    const ui::Touch at = alpha > 0.25f ? touch(f.ui, r, row.label, row.action) : ui::Touch{};
    auto &          canvas = f.ui.canvas();
    if (at.hover || at.press || row.filled) canvas.fill(r, fade(at.press || (at.hover && row.filled) ? t.thumb : t.row_hover, alpha), 8);
    const Color ink = fade(row.done ? t.added : row.warning ? t.warning : row.lead ? t.text : t.text2, alpha);
    draw_glyph(canvas, r.at_left({ 15, 15 }, 10), row.done ? Glyph::check : row.glyph, ink, row.lead);
    canvas.text({ r.x + 34, r.y, r.w - 44, r.h }, row.label, row.lead ? kTitle : kPlain, ink);
}

void Capsule::draw(const Frame & f, const Recording & r) {
    const Theme & t = f.theme;
    auto &        canvas = f.ui.canvas();
    const Rect    wave = plate(f.pill, r), header{ f.pill.x, wave.y, f.pill.w, wave.h };
    if (r.paused)
        for (const float x : { 16.f, 20.f }) canvas.fill({ f.pill.x + x, header.center().y - 4, 2.2f, 8 }, t.warning, 0.9f);
    wave_.draw(canvas, wave, { .line = r.paused ? ui::tint(kPearl, t.warning, 0.55f) : kPearl, .alpha = r.paused ? 0.34f : 0.28f, .from_right = right() });
    canvas.text({ wave.right(), header.y, header.right() - 16 - wave.right(), header.h }, time_of(r), kTimer, r.paused ? ui::tint(t.text2, t.warning, 0.72f) : t.text2, ui::Align::right);

    if (f.pill.h <= kHeader + 1) return;
    const bool prompt = copied(Action::copy_prompt), text = copied(Action::copy_text);
    const std::array rows{
        Row{ "Stop", Action::stop, Glyph::stop, true },
        Row{ r.paused ? "Resume" : "Pause", Action::pause, r.paused ? Glyph::play : Glyph::pause, true, false, r.paused },
        Row{ r.muted ? "Unmute mic" : "Mute mic", Action::mute, r.muted ? Glyph::microphone : Glyph::muted, true, false, r.muted },
        Row{ prompt ? "Copied agent prompt" : "Copy agent prompt", Action::copy_prompt, Glyph::terminal, false, prompt },
        Row{ text ? "Copied transcript" : "Copy transcript", Action::copy_text, Glyph::copy, false, text },
        Row{ "Open in Cex", Action::open, Glyph::open },
    };
    constexpr float kStep = kRow + kRowGap, kAll = rows.size() * kStep - kRowGap;
    Rect            at{ (right() ? f.pill.right() - kPanel : f.pill.x) + kPad, bottom() ? f.pill.bottom() - kHeader - kAll : f.pill.y + kHeader, kPanel - 2 * kPad, kRow };
    for (int i = 0; const Row & one : rows) {
        // A row appears when the edge of the pill is behind it.
        const float near = kHeader + kStep * float(bottom() ? int(rows.size()) - 1 - i : i);
        const float alpha = still ? 1 : smooth(kPanel - 32, kPanel, f.pill.w) * smooth(near, near + kRow, f.pill.h);
        row(f, at, one, alpha * hud::clamp01(rows_.value));
        at.y += kStep, ++i;
    }
}

void Capsule::draw(const Frame & f, const Saved & s) {
    const Theme & t = f.theme;
    auto &        canvas = f.ui.canvas();
    Rect          all = f.full.inset(kPad), header = bottom() ? all.cut_bottom(kSavedHeader) : all.cut_top(kSavedHeader);
    const Rect    close{ header.right() - 28, header.y, 28, 28 }, link{ header.x, header.y, header.w - 30, header.h };

    const ui::Touch at = touch(f.ui, link, "Open in Cex", Action::open);
    if (at.hover || at.press) canvas.fill(link, at.press ? t.thumb : t.row_hover, 8);
    const std::string_view title = s.title.empty() ? "Meeting" : std::string_view(s.title);
    const Rect             line = line_at(link, 10, 13.5f, 28);
    canvas.text(line, title, kTitle, t.text);
    draw_glyph(canvas, { line.x + std::min(std::ceil(ui::text_width(title, kTitle)), line.w) + 5, link.y + 7, 13, 13 }, Glyph::arrow, fade(t.text2, at.hover ? 1 : 0.62f));
    canvas.text(line_at(link, 10, 30.5f, 10), meeting_time(s.length_ms), { .size = 11, .digits = true }, t.text2);

    const ui::Touch over = touch(f.ui, close, "Dismiss", Action::dismiss);
    canvas.fill(close, over.hover || over.press ? t.thumb : t.row_hover, 8);
    draw_glyph(canvas, close.centered({ 15, 15 }), Glyph::close, t.text2);
    draw_ring(canvas, close, 1 - hud::clamp01(stay_ / kStay), t);

    const bool prompt = copied(Action::copy_prompt), text = copied(Action::copy_text);
    if (!bottom()) all.cut_top(kRowGap);
    row(f, all.cut_top(kRow), { prompt ? "Copied" : "Copy agent prompt", Action::copy_prompt, Glyph::terminal, true, prompt, false, true });
    all.cut_top(kRowGap);
    row(f, all.cut_top(kRow), { text ? "Copied" : "Copy transcript", Action::copy_text, Glyph::copy, false, text });
}

}  // namespace cex
