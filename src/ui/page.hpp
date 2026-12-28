// The look of the settings pages: sections, cards, and rows.
//
//     Column page(ui, area);
//     page.section("Preferences");
//     page.card([&](Card & c) {
//         if (c.toggle({ "text.badge.checkmark", "Clean up speech" }, s.cleanup_enabled)) ...;
//     });
//     return page.height();
#pragma once
#include "ui.hpp"

namespace cex::ui {

struct RowText {
    std::string_view symbol = {}, title = {}, detail = {};
    std::string_view value = {};               // Text at the right side.
    std::optional<Color> color = {};           // The color of the symbol.
};

class Card {
  public:
    Card(Ui & u, Rect area) : ui(u), area_(area), y_(area.y) {}

    // The area for the next row. A line separates it from the row before.
    Rect next(float height = size::row);
    // Draws the symbol, the title, and the detail of a row. `text_width` limits the text.
    void text(Rect row, const RowText & t, float text_width = 0);
    // A row with a control at the right side. The result of `rect` is the area of the control.
    Rect plain(const RowText & t, float control_width = 0, float height = 0);

    // Each function adds one row. They return true, or a new value, after a click.
    bool               toggle(const RowText & t, bool on, bool enabled = true, Here here = {});
    std::optional<int> choice(const RowText & t, std::initializer_list<std::string_view> labels, int selected, int disabled = -1, Here here = {});
    bool               button(const RowText & t, std::string_view label, const ButtonOptions & o = { .tone = Tone::on_card }, Here here = {});
    void               picker(const RowText & t, bool & open, std::optional<Color> dot = {}, Here here = {});  // Opens the rows of `expand`.
    // Rows that show only while `open` is true, with an animation.
    void expand(bool open, const Fn<void(Card &)> & rows, Here here = {});
    // A compact row in an open picker: a check mark if it is selected, a title, and a detail at the right. With `check`, the
    // user can select more than one row.
    bool option(std::string_view title, std::string_view detail, bool selected, bool check = false, bool enabled = true, Here here = {});
    void custom(float height, const Fn<void(Rect)> & draw) { draw(next(height)); }

    [[nodiscard]] float height() const { return y_ - area_.y; }
    [[nodiscard]] Rect  area() const { return area_; }
    // Where the value of the last row begins. A dot or a level meter goes there.
    [[nodiscard]] float value_left() const { return value_left_; }
    Ui &                ui;
    float               row_height    = size::row;         // The height of rows without a detail,
    float               detail_height = size::detail_row;  // and with one.
    bool                row_toggles = false;               // A click on any place of the row changes its switch.

  private:
    Rect  area_;
    float y_, value_left_ = 0;
    bool  first_ = true, in_picker_ = false;
};

// A problem and the button that solves it.
struct Banner {
    std::string_view symbol, title, detail, action;
};

class Column {
  public:
    Column(Ui & u, Rect area) : ui(u), area_(area), y_(area.y) {}
    Rect next(float height) { return y_ += height, Rect{ area_.x, y_ - height, area_.w, height }; }
    void gap(float height) { y_ += height; }
    void section(std::string_view title);
    void card(const Fn<void(Card &)> & rows, Here here = {});
    void note(std::string_view text, std::optional<Color> color = {});  // Small text under a card.
    // The amber box for problems. `banners` returns the row of the pressed button.
    std::optional<int> banners(std::span<const Banner> rows, Here here = {});
    bool banner(std::string_view symbol, std::string_view title, std::string_view detail, std::string_view action, Here here = {}) {
        const Banner row{ symbol, title, detail, action };
        return banners({ &row, 1 }, here).has_value();
    }

    [[nodiscard]] float height() const { return y_ - area_.y; }
    [[nodiscard]] Rect  area() const { return area_; }
    Ui &                ui;

  private:
    Rect  area_;
    float y_;
    bool  first_ = true;
};

// The area of the page content in a window of this size, and the column in the center of a page. A page with two columns
// can be wider.
Rect page_area(Size window);
Rect page_column(Rect page, float widest = size::max_column);
// Draws the title bar of a page and returns the area at its right side for buttons.
Rect page_header(Ui & ui, Rect page, std::string_view title, float widest = size::max_column);
// The part of a page under the title bar, as a column that scrolls.
ScrollState & page_body(Ui & ui, Rect page, const Fn<void(Column &)> & body, Here here = {});

// A field that filters a list, with a button that clears it. 24 or 28 points high.
FieldResult search_field(Ui & ui, Rect r, std::string & text, FieldOptions o, Here here = {});

// The top of a sheet with a list: a symbol, a field that filters the list, and a mark for the Escape key. 48 points high.
FieldResult sheet_field(Ui & ui, Rect sheet, std::string_view symbol, std::string & text, std::string_view placeholder, bool focus = true, Here here = {});
// The line at the bottom of a sheet. 30 points high.
void sheet_hint(Ui & ui, Rect sheet, std::string_view hint);

}  // namespace cex::ui
