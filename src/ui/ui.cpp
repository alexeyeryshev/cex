#include "ui.hpp"

#include "glass.hpp"

#include <cmath>

namespace cex::ui {

// --- Passes -----------------------------------------------------------------------------------------------------

void Ui::run(Pass pass, const Fn<void(Ui &)> & view, const Frame & f, Canvas & canvas, Event event, Id pane) {
    Canvas outside(nullptr, {}, canvas.scale());
    pass_   = pass;
    canvas_ = pane ? &outside : &canvas;
    pane_canvas_ = &canvas;
    pane_   = pane;
    theme_  = f.theme;
    size_   = f.size;
    event_  = std::move(event);
    key_window_ = f.key_window;
    took_event_ = redraw_ = wants_event_ = false;
    area_  = {};
    scope_ = 0;
    level_ = 0;
    calls_.clear();
    clips_.assign(1, bounds());
    if (pass == Pass::layout) {
        step_ = std::clamp(f.time - time_, 0.0, 1.0 / 30);  // After a pause, an animation continues with a normal step.
        time_ = f.time;
        ++frame_;
        next_frame_.reset();
        next_area_ = {};
    } else {
        step_ = 0;
    }
    using enum Event::Kind;
    if (pass == Pass::event) {
        if (event_.kind == move || event_.kind == down || event_.kind == up || event_.kind == right_down || event_.kind == scroll || event_.kind == pinch || event_.kind == drop) pointer_ = event_.at;
        if (event_.kind == down) press_start_ = pointer_, active_ = 0, moved_ = false;
        if (event_.kind == move && active_ && std::hypot(pointer_.x - press_start_.x, pointer_.y - press_start_.y) > 3) moved_ = true;
        hovered_ = 0;
        hovered_area_ = event_area_ = {};
        only_area_ = false;
        cursor_  = Cursor::arrow;
        tooltip_.clear();
    }
    if (pass != Pass::event) nodes_.clear();
    new_covers_.clear();
    behind_ = pass == Pass::draw && !pane && std::ranges::any_of(covers_, [&](const Cover & c) { return c.sheet && canvas.is_inside(c.rect, size::sheet_radius); });
    if (behind_) canvas.pause();

    view(*this);

    if (behind_) canvas.resume();
    covers_ = new_covers_;
    if (pass == Pass::event) {
        // A click outside the text field ends the edit.
        if (event_.kind == down && focus_ && !took_event_) focus_none();
        if (event_.kind == up) active_ = 0, moved_ = false;
        if (host_) host_->set_cursor(cursor_), host_->set_tooltip(tooltip_);
    }
    // Forget the state of controls that are gone.
    if (pass == Pass::draw && frame_ % 64 == 0) std::erase_if(kept_, [&](const auto & k) { return k.second.frame + 256 < frame_; });
}

Id Ui::id(const Here & here) {
    const Id place = mix_id(mix_id(scope_, std::hash<const void *>{}(here.at.file_name())), uint64_t{ here.at.line() } << 16 | here.at.column());
    return mix_id(place, static_cast<Id>(calls_[place]++));
}
Ui::Kept & Ui::keep(Id id, const std::type_info & type) {
    Kept & k = kept_[mix_id(id, type.hash_code())];
    k.type  = &type;
    k.frame = frame_;
    return k;
}

const Spring & Ui::spring(float target, float omega, Here here) {
    struct State {
        Spring s;
        bool   started = false;
    };
    State & k = state_for<State>(id(here));
    if (!k.started) k = { { target, 0 }, true };
    if (step_ > 0 && (k.s.value != target || k.s.velocity != 0)) {
        const float d = k.s.value - target, dt = static_cast<float>(step_), e = std::exp(-omega * dt), c = k.s.velocity + omega * d;
        k.s.value    = target + (d + c * dt) * e;
        k.s.velocity = (k.s.velocity - omega * c * dt) * e;
        if (std::abs(k.s.value - target) < 0.001f * std::max(1.f, std::abs(target)) && std::abs(k.s.velocity) < 0.05f) k.s = { target, 0 };
    }
    if (k.s.value != target) frame_after(0ms);
    return k.s;
}
void Ui::frame_after(std::chrono::milliseconds t) {
    next_area_ = !next_frame_ ? area_ : next_area_.empty() || area_.empty() ? Rect{} : next_area_.unite(area_);
    if (!next_frame_ || t < *next_frame_) next_frame_ = t;
}

// --- Input ------------------------------------------------------------------------------------------------------

bool Ui::pointer_in(Rect r) const {
    if (!r.intersect(clips_.back()).contains(pointer_)) return false;
    return std::ranges::none_of(covers_, [&](const Cover & c) { return c.level > level_ && c.rect.contains(pointer_); });
}
void Ui::node(Id id, Rect r, const TouchOptions & o) {
    if (pass_ != Pass::draw || o.label.empty()) return;
    const Rect shown = r.intersect(clips_.back());
    if (!shown.empty()) nodes_.push_back({ id, shown, std::string(o.role), std::string(o.label), std::string(o.value), o.enabled });
}

Touch Ui::touch(Rect r, const TouchOptions & o, Here here) {
    const Id me = id(here);
    Touch    t{ .start = press_start_, .at = pointer_, .mods = event_.mods, .id = me };
    node(me, r, o);
    if (!o.enabled) return t;
    using enum Event::Kind;
    const bool inside = pointer_in(r);
    if (pass_ == Pass::event) {
        if (event_.kind == down && inside && !took_event_) {
            active_ = me, took_event_ = true;
            t.double_clicked = event_.clicks == 2;
        }
        if (event_.kind == right_down && inside && !took_event_) t.right_clicked = took_event_ = true;
        if (event_.kind == up && active_ == me) {
            t.clicked = inside && !moved_, t.dropped = moved_;
            // A small movement in a button is still a click.
            if (inside && moved_ && r.contains(press_start_)) t.clicked = true;
            took_event_ = true;
        }
        if (event_.kind == activate && event_.target == me) t.clicked = took_event_ = true;
        // As for a click, the first control under the pointer gets it: a button before its row.
        if (inside && !hovered_ && (!active_ || active_ == me)) {
            hovered_ = me;
            hovered_area_ = r;
            cursor_  = o.cursor;
            tooltip_ = o.tooltip;
        }
    }
    t.hover    = inside && (!active_ || active_ == me);
    t.press    = active_ == me && (inside || moved_);
    t.dragging = active_ == me && moved_;
    return t;
}
bool Ui::behind_sheet() const {
    return std::ranges::any_of(covers_, [&](const Cover & c) { return c.level > level_ && c.rect == bounds(); });
}
bool Ui::key(KeyCode k, Mods mods) {
    if (pass_ != Pass::event || event_.kind != Event::Kind::key || took_event_ || event_.key != k || behind_sheet()) return false;
    const auto same = [&](Mods group) { return ((event_.mods & group) != 0) == ((mods & group) != 0); };
    if (!same(mod::cmd) || !same(mod::opt) || !same(mod::ctrl) || !same(mod::shift)) return false;
    return took_event_ = true;
}
std::string Ui::typed() {
    if (pass_ != Pass::event || event_.kind != Event::Kind::key || took_event_ || behind_sheet()) return {};
    if (event_.text.empty() || (event_.mods & (mod::cmd | mod::ctrl))) return {};
    size_t         i = 0;
    const char32_t c = next_char(event_.text, i);
    if (c < 32 || c == 127 || (c >= 0xf700 && c <= 0xf8ff)) return {};  // AppKit has codes there for the arrows and F1 to F35.
    took_event_ = true;
    return event_.text;
}
std::vector<std::string> Ui::dropped(Rect r) {
    if (pass_ != Pass::event || event_.kind != Event::Kind::drop || took_event_ || !pointer_in(r)) return {};
    took_event_ = true;
    return event_.files;
}

void Ui::overlay(Rect r, const Fn<void()> & body) {
    ++level_;
    new_covers_.push_back({ r, level_ });
    clips_.push_back(bounds());
    body();
    clips_.pop_back();
    --level_;
}
void Ui::glass(Rect r, const Glass & g, const Fn<void()> & body, Here here) {
    const Id me = id(here);
    if (pass_ == Pass::layout) real_glass_ = host_ && host_->place_glass(me, r, g);
    Canvas         none(nullptr, {}, canvas_->scale());
    Canvas * const before = canvas_;
    if (pass_ == Pass::draw && real_glass_) canvas_ = pane_ == me ? pane_canvas_ : &none;
    else if (g.flat) canvas_->box(r, *g.flat, { g.edge ? glass::ink(g.dark, g.dark ? 0.14f : 0.11f) : kClear, 0.5f }, g.radius);
    else glass::sheet(*canvas_, r, g.radius, g.dark);
    overlay(r, body);
    canvas_ = before;
}
void Ui::clip(Rect r, const Fn<void()> & body, float radius) {
    clips_.push_back(clips_.back().intersect(r));
    const auto s = canvas_->clip(r, radius);
    body();
    clips_.pop_back();
}

void ScrollState::reveal(float top, float bottom, float margin) {
    const float now = target.value_or(offset);
    if (top - margin < now) target = top - margin;
    else if (bottom + margin > now + view) target = bottom + margin - view;
}
ScrollState & Ui::scroll_area(Rect view, const Fn<float(Rect)> & body, Here here) {
    struct State {
        ScrollState s;
        float       velocity = 0;
        double      moved_at = -10;
    };
    State &     k   = state_for<State>(id(here));
    const float max = std::max(k.s.content - view.h, 0.f);
    if (pass_ == Pass::event && event_.kind == Event::Kind::scroll && !took_event_ && pointer_in(view) && max > 0) {
        k.s.offset   = std::clamp(k.s.offset - event_.scroll.y, 0.f, max);
        k.s.target   = {};
        k.moved_at   = time_;
        took_event_  = true;
    }
    if (k.s.target && step_ > 0) {
        const float to = std::clamp(*k.s.target, 0.f, max), omega = 22, dt = static_cast<float>(step_), d = k.s.offset - to, e = std::exp(-omega * dt), c = k.velocity + omega * d;
        k.s.offset = to + (d + c * dt) * e;
        k.velocity = (k.velocity - omega * c * dt) * e;
        k.moved_at = time_;
        if (std::abs(k.s.offset - to) < 0.25f) k.s.offset = to, k.s.target = {}, k.velocity = 0;
        else frame_after(0ms);
    }
    if (pass_ != Pass::event) k.s.offset = std::clamp(k.s.offset, 0.f, max);
    k.s.view = view.h;
    // The content is on whole pixels, so the thin lines are sharp.
    const float top   = view.y - std::round(k.s.offset * canvas_->scale()) / canvas_->scale();
    const auto  outer = std::exchange(scroll_, { &k.s, top });
    clip(view, [&] { k.s.content = body({ view.x, top, view.w, view.h }); });
    scroll_ = outer;

    // The scroll bar shows for a short time after a movement, and while the pointer is on it.
    if (max > 0) {
        const Rect  lane{ view.right() - 10, view.y + 4, 10, view.h - 8 };
        const float length = std::max(lane.h * view.h / k.s.content, 28.f);
        const Rect  bar{ lane.right() - 7, lane.y + (lane.h - length) * k.s.offset / max, 5, length };
        const Touch t = touch(lane, {}, here);
        if (t.dragging && pass_ == Pass::event) k.s.offset = std::clamp((pointer_.y - lane.y - length / 2) / (lane.h - length) * max, 0.f, max);
        const double quiet = time_ - k.moved_at;
        const float  alpha = t.hover || t.dragging ? 1 : quiet < 0.8 ? 1 : static_cast<float>(1 - (quiet - 0.8) / 0.25);
        if (alpha > 0) {
            canvas_->fill(bar, fade(theme_.text, 0.28f * alpha), 2.5f);
            if (!t.hover && !t.dragging) frame_after(quiet < 0.8 ? std::chrono::milliseconds(static_cast<int>((0.8 - quiet) * 1000) + 1) : 0ms);
        }
    }
    return k.s;
}

void Ui::scroll_keys(ScrollState & s, float step) {
    const float page = std::max(s.view - step, step), far = s.content;
    const std::pair<KeyCode, float> keys[] = { { key::up, -step }, { key::down, step }, { key::page_up, -page }, { key::page_down, page }, { key::home, -far }, { key::end, far } };
    for (const auto & [k, by] : keys)
        if (key(k)) s.target = std::clamp(s.target.value_or(s.offset) + by, 0.f, std::max(s.content - s.view, 0.f));
}
float Ui::lit(Rect row, std::string_view title) {
    if (reveal_.empty() || !equal_ascii(title, reveal_)) return 0;
    if (reveal_start_ < 0) {
        if (pass_ != Pass::layout) return 0;
        reveal_start_ = time_;
        if (scroll_.state) scroll_.state->reveal(row.y - scroll_.top, row.bottom() - scroll_.top, 40);
        frame_after(0ms);
    }
    const double age = time_ - reveal_start_;
    if (age > 1.6) return reveal_.clear(), 0;
    frame_after(age < 0.9 ? std::chrono::milliseconds(static_cast<int>((0.9 - age) * 1000) + 1) : 0ms);
    return age < 0.9 ? 1 : static_cast<float>((1.6 - age) / 0.7);
}

// --- Controls ---------------------------------------------------------------------------------------------------

float Ui::button_width(std::string_view label, std::string_view symbol) {
    return std::ceil((symbol.empty() ? 0 : 15) + text_width(label, { .size = size::control, .weight = Weight::medium }) + size::segment_pad * 2);
}
bool Ui::button(Rect r, std::string_view label, const ButtonOptions & o, Here here) {
    const Touch t = touch(r, { .label = label.empty() ? o.tooltip : label, .tooltip = o.tooltip, .enabled = o.enabled }, here);
    if (canvas_->shows(r)) {
        const Color base = o.tone == Tone::plain ? theme_.button : o.tone == Tone::on_card ? theme_.button_on_card : o.tone == Tone::accent ? theme_.accent : theme_.danger_fill;
        const bool  filled = o.tone == Tone::accent || o.tone == Tone::danger;
        Color       fill = base;
        if (t.press) fill = o.tone == Tone::plain ? theme_.button_press : theme_.dark ? mix(base, theme_.key_edge, 0.25f) : mix(base, theme_.text, 0.18f);
        else if (t.hover) fill = o.tone == Tone::plain ? theme_.button_hover : mix(base, theme_.dark ? theme_.knob : theme_.text, 0.08f);
        canvas_->box(r, fill, { filled ? mix(fill, theme_.knob, 0.12f) : theme_.card_rim }, size::control_radius);
        const Color ink = fade(o.tone == Tone::accent ? theme_.accent_text : filled ? theme_.knob : theme_.text, o.enabled ? 1 : 0.45f);
        const Font  font{ .size = size::control, .weight = Weight::medium };
        if (label.empty()) {
            canvas_->symbol(r, o.symbol, 9.5f, ink, Weight::medium);
        } else {
            const float w = text_width(label, font) + (o.symbol.empty() ? 0 : 15);
            Rect        in = r.centered({ std::min(w, r.w - 8), r.h });
            if (!o.symbol.empty()) canvas_->symbol(in.cut_left(15).at_left({ 11, 11 }), o.symbol, 9.5f, ink, Weight::medium);
            canvas_->text({ in.x, in.y, in.w + 2, in.h + 0.5f }, label, font, ink);
        }
    }
    return t.clicked;
}
bool Ui::icon_button(Rect r, std::string_view symbol, const IconOptions & o, Here here) {
    const Touch t = touch(r, { .label = o.tooltip.empty() ? symbol : o.tooltip, .tooltip = o.tooltip, .enabled = o.enabled }, here);
    // The box makes tall symbols such as "trash" as large as the others.
    canvas_->symbol(r.centered({ o.size + 2.5f, o.size + 2.5f }), symbol, o.size, fade(t.press ? theme_.text2 : t.hover ? theme_.text : o.color.value_or(theme_.text3), o.enabled ? 1 : 0.4f), o.weight);
    return t.clicked;
}
bool Ui::toggle(Rect r, bool on, std::string_view label, bool enabled, Here here) {
    const auto a = area(r.inset(-4));
    // The area is larger than the switch, so it is easy to hit.
    const Touch    t = touch(r.inset(-8), { .label = label, .value = on ? "1" : "0", .role = "switch", .enabled = enabled }, here);
    const Spring & s = spring(on ? 1.f : 0.f, 30, here);
    if (canvas_->shows(r)) {
        const float k = std::clamp(s.value, 0.f, 1.f), alpha = enabled ? 1 : 0.45f;
        Color       track = mix(theme_.switch_off, theme_.accent, k);
        if (t.press) track = theme_.dark ? mix(track, theme_.key_edge, 0.25f) : mix(track, theme_.text, 0.16f);
        else if (t.hover) track = mix(track, theme_.dark ? theme_.knob : theme_.text, 0.06f);
        canvas_->box(r, fade(track, alpha), { fade(mix(fade(theme_.text3, 0.45f), theme_.accent, k), alpha) }, r.h / 2);
        // The knob becomes wider while it moves.
        const float w = 20 + std::min(std::abs(s.velocity) * 0.4f, 2.5f) + (t.press ? 2 : 0), h = r.h - 4;
        canvas_->box({ r.x + 2 + k * (r.w - 4 - w), r.y + 2, w, h }, fade(mix(theme_.knob_off, theme_.knob, k), alpha), { kClear, 0 }, h / 2, { gray(0, 0.11f), 2, 0.5f });
    }
    return t.clicked;
}

namespace {
constexpr Font kSegmentFont{ .size = size::sub, .weight = Weight::medium };
float          segment_width(std::string_view label) { return std::ceil(text_width(label, kSegmentFont)) + size::segment_pad * 2; }
}  // namespace
float Ui::segments_width(std::span<const std::string_view> labels) {
    float w = 0;
    for (const auto l : labels) w += segment_width(l);
    return w;
}
std::optional<int> Ui::segments(Rect r, std::span<const std::string_view> labels, int selected, std::string_view label, int disabled, Here here) {
    std::optional<int> chosen;
    const int          n = static_cast<int>(labels.size());
    if (!n) return {};
    const auto  a  = area(r.inset(-2));
    const float at = std::clamp(spring(static_cast<float>(selected), 36, here).value, 0.f, static_cast<float>(n - 1));
    std::vector<Rect> cells;
    float             x = r.x;
    for (const auto l : labels) cells.push_back({ x, r.y, segment_width(l), r.h }), x += cells.back().w;
    canvas_->box(r, theme_.well, { theme_.card_rim }, size::control_radius);
    const size_t i0 = static_cast<size_t>(at), i1 = std::min(i0 + 1, cells.size() - 1);
    const float  f = at - static_cast<float>(i0);
    const bool   on_disabled = std::abs(at - static_cast<float>(disabled)) < 0.5f;
    canvas_->box({ std::lerp(cells[i0].x, cells[i1].x, f) + 2, r.y + 2, std::lerp(cells[i0].w, cells[i1].w, f) - 4, r.h - 4 }, on_disabled ? mix(theme_.thumb, theme_.well, 0.5f) : theme_.thumb,
                 { fade(theme_.card_rim, 0.9f), 0.5f }, size::control_radius - 2, { gray(0, 0.07f), 1, 0.5f });
    const auto s = scope("segments");
    for (int i = 0; i < n; ++i) {
        const Rect  cell = cells[static_cast<size_t>(i)];
        const auto  text = labels[static_cast<size_t>(i)];
        const bool  off  = i == disabled;
        const std::string name = label.empty() ? std::string(text) : std::format("{}: {}", label, text);
        const Touch t   = touch(cell.inset(0, -4), { .label = name, .value = i == selected ? "1" : "0", .role = "tab", .enabled = !off }, here);
        const float lit = std::clamp(1 - std::abs(at - static_cast<float>(i)), 0.f, 1.f);
        canvas_->text(cell.inset(size::segment_pad - 2, 0), text, { .size = size::sub, .weight = lit > 0.5f && !off ? Weight::medium : Weight::regular },
                      off ? theme_.text3 : mix(theme_.text2, theme_.text, std::max(lit, t.hover ? 0.55f : 0.f)), Align::center);
        if (t.clicked && i != selected) chosen = i;
    }
    return chosen;
}
void Ui::radio(Point c, bool on, const Touch & t, Here here) {
    const auto  a = area({ c.x - 10, c.y - 10, 20, 20 });
    const float k = std::clamp(animate(on, 30, here), 0.f, 1.f);
    const Color ring = t.press ? mix(theme_.switch_off, theme_.text, 0.45f) : t.hover ? mix(theme_.switch_off, theme_.text2, 0.35f) : theme_.switch_off;
    canvas_->box({ c.x - 8, c.y - 8, 16, 16 }, mix(theme_.well, theme_.accent, k), { mix(ring, theme_.accent, k) }, 8);
    if (const float d = 3 + 3 * k; k > 0.01f) canvas_->fill({ c.x - d / 2, c.y - d / 2, d, d }, fade(theme_.accent_text, k), d / 2);
}
FieldResult Ui::text_field(Rect r, std::string & text, const FieldOptions & o, Here here) {
    FieldResult out;
    const Touch t  = touch(r, { .label = o.label.empty() ? o.placeholder : o.label, .value = text, .role = "field", .cursor = Cursor::text }, here);
    const Id    me = t.id;
    const Rect  in = o.boxed ? r.inset(8, o.multiline ? 5 : 0) : r;
    const bool  focus = o.focus && !behind_sheet();
    using enum Event::Kind;
    if (pass_ == Pass::event && host_) {
        const bool wants = (event_.kind == down && active_ == me) || t.clicked || focus;
        if (wants && focus_ != me) {
            focus_ = me;
            host_->begin_edit(me, text, o, theme_);
            host_->place_edit(in, clips_.back());
            host_->redraw();
        }
        if (focus_ == me && event_.kind == edit) {
            std::string now = host_->edit_text();
            if (o.max_bytes && now.size() > o.max_bytes) host_->set_edit_text(now = std::string(cut(now, o.max_bytes)));
            out.changed = now != text;
            text        = std::move(now);
            took_event_ = true;
        }
        if (focus_ == me && event_.kind == Event::Kind::key) {
            if (event_.key == key::escape) out.cancelled = took_event_ = true;
            if (event_.key == key::enter && (!o.multiline || (event_.mods & mod::cmd))) out.submitted = took_event_ = true;
        }
    }
    out.focused = focus_ == me;
    if (pass_ == Pass::draw && host_ && focus && !focus_) wants_event_ = true;
    if (o.boxed) canvas_->box(r, theme_.field, { out.focused ? theme_.accent_ink : t.hover ? theme_.text3 : theme_.card_rim, out.focused ? 1.f : 0.5f }, size::control_radius);
    if (out.focused && host_ && host_->draws_edit()) {
        if (pass_ == Pass::draw) {
            host_->place_edit(in, clips_.back());
            if (text != host_->edit_text()) host_->set_edit_text(text);
        }
        if (text.empty()) canvas_->text(o.multiline ? Rect{ in.x, in.y, in.w, o.font.size * 1.4f } : in, o.placeholder, o.font, theme_.text3);
        return out;
    }
    const Color ink = text.empty() ? theme_.text3 : o.color.value_or(theme_.text);
    if (o.multiline) canvas_->text({ in.x, in.y }, TextBlock(text.empty() ? o.placeholder : std::string_view(text), o.font, ink, in.w));
    else canvas_->text(in, text.empty() ? o.placeholder : std::string_view(text), o.font, ink);
    return out;
}
void Ui::focus_none() {
    if (std::exchange(focus_, 0) && host_) host_->end_edit();
}
void Ui::menu(Point at, std::vector<MenuItem> items) {
    if (host_) host_->show_menu(std::move(items), at);
}

// --- Parts of the look ------------------------------------------------------------------------------------------

Font Ui::title_font(float size) const {
    if (theme_.skin == Skin::holy) return { .size = size * 1.1f, .cinzel = true };
    return { .size = size, .weight = Weight::semibold };
}
float Ui::title_width(std::string_view text) const { return std::ceil(text_width(text, title_font(size::title))) + 15; }
void  Ui::title(Rect box, std::string_view text, const TitleOptions & o) {
    Font font = title_font(o.size);
    if (const float w = text_width(text, font); w > box.w) font.size *= std::max(box.w / w, 0.8f);  // The capitals are wide.
    if (theme_.skin != Skin::holy) return canvas_->text(box, text, font, o.quiet ? theme_.text2 : theme_.text, o.align);
    if (o.quiet) return canvas_->text(box, text, font, mix(theme_.text2, theme_.accent_ink, 0.45f), o.align);
    const auto [top, bottom] = title_gold(theme_.dark);
    canvas_->text(box, text, font, Gradient{ top, bottom }, o.align);
}

void Ui::card(Rect r, float radius) { canvas_->box(r, theme_.card, { theme_.card_rim, 0.75f }, radius); }
void Ui::hover_pill(Rect row, const Touch & t, float radius) {
    if (t.hover || t.press) canvas_->fill(row.inset(4), t.press ? mix(theme_.row_hover, theme_.button_press, 0.5f) : theme_.row_hover, radius);
}
void Ui::chip(Rect r, std::string_view label, const Font & f) {
    canvas_->box(r, theme_.well, { theme_.card_rim }, 5);
    canvas_->text(r, label, f, theme_.text2, Align::center);
}
void Ui::dot(Point c, Color color) { canvas_->fill({ c.x - 3, c.y - 3, 6, 6 }, color, 3); }
void Ui::level_bars(Rect r, int lit) {
    for (int i = 0; i < 3; ++i) {
        const float h = r.h * static_cast<float>(5 + 3 * i) / 11;
        canvas_->fill({ r.x + static_cast<float>(i) * 4.5f, r.bottom() - h, 2.5f, h }, i < lit ? theme_.ok : theme_.meter_off, 1.25f);
    }
}
void Ui::empty_state(Rect area, std::string_view symbol, std::string_view title, std::string_view detail) {
    const float cy = area.center().y;
    const Rect  badge{ area.center().x - 24, cy - 64, 48, 48 };
    canvas_->box(badge, theme_.card, { theme_.card_rim }, 12);
    canvas_->symbol(badge.inset(13), symbol, 19, theme_.text2);
    this->title({ area.x + 20, cy, area.w - 40, 20 }, title, { .size = size::headline, .align = Align::center });
    canvas_->text({ area.x + 20, cy + 24, area.w - 40, 16 }, detail, { .size = size::sub }, theme_.text2, Align::center);
}
namespace {
// A sheet without its edge and its round corners, in whole points. The window can draw this part again without the rest.
Rect inner_part(Rect sheet) {
    const Rect  r = sheet.inset(1, size::sheet_radius);
    const float x = std::ceil(r.x), y = std::ceil(r.y);
    return { x, y, std::floor(r.right()) - x, std::floor(r.bottom()) - y };
}
}  // namespace
bool Ui::sheet(Rect r, const Fn<void()> & body) {
    bool       closed = false;
    const auto inside = area(inner_part(r));
    overlay(bounds(), [&] {
        new_covers_.push_back({ r, level_, true });
        if (std::exchange(behind_, false)) {
            canvas_->resume();
            canvas_->fill(r, theme_.card);
        } else {
            canvas_->dim(bounds(), r.inset(size::sheet_radius), theme_.scrim);
            canvas_->box(r, theme_.card, { theme_.sheet_rim }, size::sheet_radius, { theme_.sheet_shadow, 28, 12 });
        }
        if (pass_ == Pass::event && event_.kind == Event::Kind::down && !r.contains(pointer_)) closed = took_event_ = true;
        clip(r, body, size::sheet_radius);
        if (key(key::escape)) closed = true;
    });
    return closed;
}
void Ui::redraw_sheet(Rect r) {
    if (pass_ == Pass::event && event_.kind != Event::Kind::move) event_area_ = inner_part(r), only_area_ = true;
}

}  // namespace cex::ui
