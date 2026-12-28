// The bar at the top of a page that adds an entry to the list under it: two text fields and a button.
//
//     ui::FieldPair draft;                                              // A member of the page.
//
//     const ui::AddBar  bar(ui::page_column(page), true);
//     const FieldResult f = bar.draw(ui, draft, "What you say", "What to type");
//     if (f.submitted) add(ui);                                         // Return, or a click on "Add".
//     if (f.cancelled) draft = {}, draft.focus(ui, 0);                  // Escape.
//     bar.note(ui, "Set how a name or phrase should be spelled.");
//     bar.list(ui, page, size::section_gap, [&](Rect area) { ...; return height; });
#pragma once
#include "page.hpp"

namespace cex::ui {

// Two text fields that belong together. One of them has the keyboard while the window has it, and Tab selects the other one.
struct FieldPair {
    std::string left, right;
    int         active = 0;      // 0: left, 1: right.
    bool        select = false;  // The active field selects its text when it gets the keyboard.

    [[nodiscard]] bool empty() const { return left.empty() && right.empty(); }
    void               focus(Ui & ui, int field);  // Gives the keyboard to a field and selects its text.
    FieldResult        draw(Ui & ui, Rect left_area, Rect right_area, std::string_view left_hint, std::string_view right_hint);
};

struct AddBar {
    Rect area, left, right, arrow, button;
    bool with_arrow;

    AddBar(Rect column, bool arrow);  // `column` comes from `page_column`. With the arrow, the left text becomes the right text.
    // `submitted` is also true after a click on the button. Escape in empty fields is for the window.
    FieldResult draw(Ui & ui, FieldPair & pair, std::string_view left_hint, std::string_view right_hint) const;
    void        surface(Ui & ui) const { ui.card(area, size::control_radius + 8); }
    void        note(Ui & ui, std::string_view text) const;
    // The rest of the page, from `gap` points under the bar. The body draws the list, and returns its height. It scrolls.
    ScrollState & list(Ui & ui, Rect page, float gap, const Fn<float(Rect)> & body) const;
};

// The card in the place of a list without entries. 84 points high.
float empty_list(Ui & ui, Rect list, std::string_view title, std::string_view detail);

}  // namespace cex::ui
