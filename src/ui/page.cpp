#include "page.hpp"

namespace cex::ui {

Rect Card::next(float height) {
    const Rect r{ area_.x, y_, area_.w, height };
    if (!std::exchange(first_, false) && !in_picker_) ui.canvas().hairline(r.x + 1, r.y, r.w - 2, ui.theme().separator);
    y_ += height;
    return r;
}
void Card::text(Rect row, const RowText & t, float width) {
    Canvas &      c  = ui.canvas();
    const Theme & th = ui.theme();
    Rect          in = row.inset(size::row_pad, 0);
    if (width > 0) in.w = width;
    if (const float k = ui.lit(row, t.title); k > 0) c.fill(row.inset(4), tint(th.card, th.accent, 0.22f * k), size::badge_radius);
    if (!t.symbol.empty()) c.symbol(in.cut_left(size::row_icon).at_left({ 15, 15 }), t.symbol, size::body, t.color.value_or(th.text3));
    const Font title{ .size = size::body, .weight = Weight::medium };
    if (t.detail.empty()) return c.text(in.moved(0, 0.5f), t.title, title, th.text);
    const float top = row.y + (row.h - 33) / 2;
    c.text({ in.x, top, in.w, 18 }, t.title, title, th.text);
    c.text({ in.x, top + 18, in.w, 15 }, t.detail, { .size = size::micro }, th.text2);
}
Rect Card::plain(const RowText & t, float control, float height) {
    const Rect r = next(height > 0 ? height : t.detail.empty() ? row_height : detail_height);
    const float side = control > 0 ? control + 10 : 0;
    float       w = r.w - 2 * size::row_pad - side;
    if (!t.value.empty()) {
        const Font  font{ .size = size::body, .weight = Weight::medium };
        const float title = text_width(t.title, font) + (t.symbol.empty() ? 0 : size::row_icon) + 26;  // Room for a dot or a meter.
        const float vw    = std::min(text_width(t.value, font) + 1, std::max(w - title, w * 0.6f));
        value_left_       = r.right() - size::row_pad - side - vw;
        ui.canvas().text(Rect{ value_left_, r.y + 0.5f, vw, r.h }, t.value, font, ui.theme().text, Align::right);
        w -= vw + 12;
    }
    text(r, t, w);
    return r.at_right({ control, r.h }, size::row_pad);
}

bool Card::toggle(const RowText & t, bool on, bool enabled, Here here) {
    const Rect at      = plain(t, size::switch_w);
    const bool clicked = ui.toggle(at.at_right({ size::switch_w, size::switch_h }), on, t.title, enabled, here);
    return clicked || (row_toggles && ui.touch({ area_.x, at.y, area_.w, at.h }, { .enabled = enabled }, here).clicked);
}
std::optional<int> Card::choice(const RowText & t, std::initializer_list<std::string_view> labels, int selected, int disabled, Here here) {
    const std::span list(labels.begin(), labels.size());
    const float     w = Ui::segments_width(list);
    return ui.segments(plain(t, w).at_right({ w, size::control_h }), list, selected, t.title, disabled, here);
}
bool Card::button(const RowText & t, std::string_view label, const ButtonOptions & o, Here here) {
    const float w = Ui::button_width(label, o.symbol);
    return ui.button(plain(t, w).at_right({ w, size::control_h }), label, o, here);
}
void Card::picker(const RowText & t, bool & open, std::optional<Color> dot, Here here) {
    const Rect  row{ area_.x, y_, area_.w, t.detail.empty() ? row_height : detail_height };
    const Touch touch = ui.touch(row, { .label = t.title, .value = t.value }, here);
    ui.hover_pill(row, touch);
    const Rect at = plain(t, 8, row.h);
    ui.canvas().symbol(at.at_right({ 10, 10 }), ui.animate(open, 30, here) > 0.5f ? "chevron.down" : "chevron.right", 9, ui.theme().text3, Weight::medium);
    if (dot) ui.dot({ value_left_ - 11, row.center().y }, *dot);
    if (touch.clicked) open = !open;
}
void Card::expand(bool open, const Fn<void(Card &)> & rows, Here here) {
    const float k = ui.animate(open, 30, here);
    if (k <= 0) return;
    float &    full = ui.state<float>(here);
    const auto s    = ui.scope("expand");
    const Rect shown{ area_.x + 1, y_, area_.w - 2, full * k };
    ui.canvas().hairline(area_.x + 1, y_, area_.w - 2, ui.theme().separator);
    ui.canvas().fill({ shown.x, shown.y, shown.w, std::max(shown.h - 0.5f, 0.f) }, ui.theme().picker_well);
    ui.clip(shown, [&] {
        Card inner(ui, { area_.x, y_, area_.w, full });
        inner.in_picker_ = true;
        inner.y_ += 4;
        rows(inner);
        full = inner.height() + 4;
    });
    y_ += full * k;
}
bool Card::option(std::string_view title, std::string_view detail, bool selected, bool check, bool enabled, Here here) {
    const Rect    r = next(size::picker_row);
    const Theme & t = ui.theme();
    const Touch   touch = ui.touch(r, { .label = title, .value = selected ? "1" : "0", .role = check ? "switch" : "tab", .enabled = enabled }, here);
    ui.hover_pill(r, touch);
    if (selected) ui.canvas().symbol({ r.x + size::row_pad + 1, r.center().y - 6.5f, 13, 13 }, "checkmark", size::sub, t.link(), Weight::medium);
    Rect        in = r.inset(size::row_pad, 0);
    in.cut_left(size::row_icon);
    const Font  small{ .size = size::caption };
    const float w = std::min(text_width(detail, small) + 1, in.w * 0.6f);
    ui.canvas().text(in.cut_right(w), detail, small, t.text3, Align::right);
    ui.canvas().text(in, title, { .size = size::body, .weight = selected ? Weight::medium : Weight::regular }, fade(t.text, enabled ? 1 : 0.5f));
    return touch.clicked;
}
void Column::section(std::string_view title) {
    if (!std::exchange(first_, false)) gap(size::section_gap);
    else gap(20);
    ui.title({ area_.x + size::row_pad, y_ - 24.5f, area_.w / 2, 20 }, title, { .size = size::body, .quiet = true });
}
void Column::card(const Fn<void(Card &)> & rows, Here here) {
    first_         = false;
    float & height = ui.state<float>(here);
    ui.card({ area_.x, y_, area_.w, height });
    const auto s = ui.scope("card");
    Card       card(ui, { area_.x, y_, area_.w, height });
    rows(card);
    height = card.height();
    y_ += height;
}
void Column::note(std::string_view text, std::optional<Color> color) {
    const TextBlock block(text, { .size = size::caption }, color.value_or(ui.theme().text3), area_.w - 2 * size::row_pad, 15);
    ui.canvas().text({ area_.x + size::row_pad, y_ + 8 }, block);
    y_ += 8 + block.size().h;
}
std::optional<int> Column::banners(std::span<const Banner> rows, Here here) {
    if (rows.empty()) return {};
    first_ = false;
    std::optional<int> clicked;
    const Theme &      t      = ui.theme();
    const auto         detail = [&](const Banner & b) {  // In a narrow window, it can need two lines.
        return TextBlock(b.detail, { .size = size::micro }, t.text2, area_.w - 2 * size::row_pad - Ui::button_width(b.action) - 42, 15, 2);
    };
    const auto height = [&](const Banner & b) { return 41 + detail(b).size().h; };
    ui.canvas().box({ area_.x, y_, area_.w, std::ranges::fold_left(rows | std::views::transform(height), 0.f, std::plus{}) }, t.warning_surface, { t.warning_rim }, size::card_radius);
    for (int i = 0; const Banner & b : rows) {
        const Rect  r = next(height(b));
        const float w = Ui::button_width(b.action), top = r.y + 11.5f;
        if (i) ui.canvas().hairline(r.x + 1, r.y, r.w - 2, t.warning_rim);
        Rect in = r.inset(size::row_pad, 0);
        if (ui.button(in.cut_right(w).at_right({ w, size::control_h }), b.action, { .tone = Tone::on_card }, here)) clicked = i;
        ui.canvas().symbol(in.cut_left(30).at_left({ 18, 18 }), b.symbol, size::title, t.warning, Weight::medium);
        ui.canvas().text({ in.x, top, in.w - 12, 18 }, b.title, { .size = size::body, .weight = Weight::semibold }, t.text);
        ui.canvas().text({ in.x, top + 18 }, detail(b));
        ++i;
    }
    gap(16);
    return clicked;
}

Rect page_area(Size w) { return { size::sidebar, size::body_inset, w.w - size::sidebar - size::body_inset, w.h - 2 * size::body_inset }; }
Rect page_column(Rect page, float widest) {
    const float w = std::clamp(page.w - 2 * size::page_pad, 200.f, widest);
    return { page.x + (page.w - w) / 2, page.y, w, page.h };
}
Rect page_header(Ui & ui, Rect page, std::string_view title, float widest) {
    const Rect bar = page_column({ page.x, page.y, page.w, size::header }, widest);
    ui.title({ bar.x, bar.y, std::min(210.f, bar.w), bar.h + 1 }, title);
    ui.canvas().hairline(page.x + 0.5f, page.y + size::header, page.w - 1, ui.theme().divider);
    return { bar.x + 210, bar.y, std::max(bar.w - 210, 0.f), bar.h };
}

ScrollState & page_body(Ui & ui, Rect page, const Fn<void(Column &)> & body, Here here) {
    const Rect    view{ page.x + 1, page.y + size::header + 0.5f, page.w - 2, page.h - size::header - 1.5f };
    ScrollState & scroll = ui.scroll_area(view, [&](Rect r) {
        const Rect column = page_column(page);
        Column     c(ui, { column.x, r.y - 0.5f, column.w, r.h });
        c.gap(16);
        body(c);
        c.gap(22.5f);  // The last card ends 24 points above the end of the page.
        return c.height();
    }, here);
    if (!ui.editing()) ui.scroll_keys(scroll);
    return scroll;
}

FieldResult search_field(Ui & ui, Rect r, std::string & text, FieldOptions o, Here here) {
    struct State {
        bool lit = false, wants_focus = false;
    };
    State &       s = ui.state<State>(here);
    const Theme & t = ui.theme();
    const bool    lit = s.lit || !text.empty();
    ui.canvas().box(r, t.field, { lit ? t.accent_ink : ui.hovers(r) ? t.text3 : t.card_rim, lit ? 1.f : 0.5f }, r.h > size::control_h ? 7 : size::control_radius);
    ui.canvas().symbol({ r.x + 9, r.center().y - 6.5f, 13, 13 }, "magnifyingglass", size::micro, t.text3, Weight::medium);
    o.boxed = false;
    o.focus = o.focus || s.wants_focus;
    FieldResult f = ui.text_field({ r.x + 27, r.y, r.w - (text.empty() ? 35 : 55), r.h }, text, o, here);
    if (!text.empty() && ui.icon_button({ r.right() - 24, r.center().y - 10, 20, 20 }, "xmark.circle.fill", { .tooltip = "Clear", .size = size::sub })) {
        text.clear();
        ui.focus_none();
        f = { .changed = true };
    }
    // The symbol is also a part of the field.
    s = { f.focused, (s.wants_focus || ui.touch(r, { .cursor = Cursor::text }).press) && !f.focused };
    return f;
}

FieldResult sheet_field(Ui & ui, Rect r, std::string_view symbol, std::string & text, std::string_view placeholder, bool focus, Here here) {
    const Theme & t = ui.theme();
    ui.canvas().symbol({ r.x + 14, r.y + 15, 18, 18 }, symbol, 14, t.text2, Weight::medium);
    const FieldResult f = ui.text_field({ r.x + 40, r.y + 14, r.w - 92, 20 }, text, { .placeholder = placeholder, .font = { .size = 14 }, .boxed = false, .focus = focus }, here);
    ui.chip({ r.right() - 44, r.y + 14, 30, 20 }, "Esc");
    ui.canvas().hairline(r.x, r.y + 48, r.w, t.separator);
    return f;
}
void sheet_hint(Ui & ui, Rect r, std::string_view hint) {
    ui.canvas().hairline(r.x, r.bottom() - 30, r.w, ui.theme().separator);
    ui.canvas().text({ r.x + 16, r.bottom() - 22, r.w - 32, 14 }, hint, { .size = size::micro }, ui.theme().text2);
}

}  // namespace cex::ui
