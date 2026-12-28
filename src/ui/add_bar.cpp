#include "add_bar.hpp"

namespace cex::ui {

void FieldPair::focus(Ui & ui, int field) {
    ui.focus_none();
    active = field, select = true;
}
FieldResult FieldPair::draw(Ui & ui, Rect left_area, Rect right_area, std::string_view left_hint, std::string_view right_hint) {
    if (ui.key(key::tab) || ui.key(key::tab, mod::shift)) focus(ui, 1 - active);
    FieldResult out;
    for (int i = 0; i < 2; ++i) {
        const FieldResult f = ui.text_field(i ? right_area : left_area, i ? right : left, { .placeholder = i ? right_hint : left_hint, .focus = active == i && ui.key_window(), .select = select });
        if (f.focused) active = i, select = false, out.focused = true;
        out.changed |= f.changed, out.submitted |= f.submitted, out.cancelled |= f.cancelled;
    }
    return out;
}

AddBar::AddBar(Rect column, bool arrow_) : area{ column.x, column.y + size::header + 16, column.w, size::control_h + 16 }, with_arrow(arrow_) {
    const float gap = with_arrow ? 32 : 8;
    Rect        in  = area.inset(8);
    button          = in.cut_right(Ui::button_width("Add", "plus"));
    in.cut_right(12);
    left  = in.cut_left((in.w - gap) / 2);
    right = in.cut_right(left.w);
    arrow = in.centered({ 12, 12 });
}
FieldResult AddBar::draw(Ui & ui, FieldPair & pair, std::string_view left_hint, std::string_view right_hint) const {
    surface(ui);
    FieldResult out;
    const Event & e = ui.event();
    if (!(ui.handling() && e.kind == Event::Kind::key && e.key == key::escape && pair.empty())) out = pair.draw(ui, left, right, left_hint, right_hint);
    if (with_arrow) ui.canvas().symbol(arrow, "arrow.right", size::micro, ui.theme().text3, Weight::medium);
    if (ui.button(button, "Add", { .symbol = "plus", .tone = Tone::on_card })) out.submitted = true;
    return out;
}
void AddBar::note(Ui & ui, std::string_view text) const {
    const Rect r{ area.x + size::row_pad, area.bottom() + 8, area.w - 2 * size::row_pad, 15 };
    ui.touch(r, { .label = text, .role = "text", .enabled = false });  // Only for VoiceOver.
    ui.canvas().text(r, text, { .size = size::caption }, ui.theme().text3);
}
ScrollState & AddBar::list(Ui & ui, Rect page, float gap, const Fn<float(Rect)> & body) const {
    // One point more at the top shows the edge of the first card.
    const float   top    = area.bottom() + gap - 1;
    ScrollState & scroll = ui.scroll_area({ page.x + 1, top, page.w - 2, page.bottom() - 1 - top }, [&](Rect r) { return 1 + body({ area.x, r.y + 1, area.w, r.h }) + 24; });
    ui.scroll_keys(scroll);
    return scroll;
}

float empty_list(Ui & ui, Rect list, std::string_view title, std::string_view detail) {
    list.h        = 84;
    const float y = list.center().y + 0.5f;
    ui.card(list);
    ui.canvas().text({ list.x, y - 20, list.w, 20 }, title, { .weight = Weight::medium }, ui.theme().text2, Align::center);
    ui.canvas().text({ list.x, y, list.w, 20 }, detail, { .size = size::sub }, ui.theme().text3, Align::center);
    return list.h;
}

}  // namespace cex::ui
