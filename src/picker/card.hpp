// The panel of the paste picker without its window: a search field, the list, and a preview of the selected row.
//
//     PasteCard card(std::move(items), now_ms());
//     card.act = [&](PasteCard::Action a, PickItem item) { ... };
//     card.draw(ui, { 0, 0, PasteCard::kSize.w, PasteCard::kSize.h });
//
// The keys: ↑ ↓ J K and the page keys select, ↵ pastes, 1 to 9 paste a row, ← → change the filter, ⇥ shows the raw text,
// ⌘C copies, ⌘O shows the file in the Finder, Escape clears the search or closes. All other letters start a search.
#pragma once
#include "../ui/ui.hpp"
#include "list.hpp"
#include "preview.hpp"

#include <map>

namespace cex {

class PasteCard : NoCopy {
  public:
    static constexpr ui::Size kSize{ 700, 514 };
    enum class Action : uint8_t { paste, copy, open, close };

    PasteCard(std::vector<PickItem> items, int64_t now_ms) : list(std::move(items), now_ms) {}
    void                           draw(ui::Ui & ui, ui::Rect card);
    [[nodiscard]] static ui::Theme theme();  // Dark, like the glass.

    // The item has the text that the user sees, so it can be the raw text. For `close`, the item is empty.
    Fn<void(Action, PickItem)> act;
    Fn<void()>                 changed = [] {};  // A preview arrived, for example. Draw again.
    PickList                   list;

  private:
    void keys(ui::Ui & ui);
    void draw_search(ui::Ui & ui, ui::Rect r);
    void draw_list(ui::Ui & ui, ui::Rect r);
    void draw_row(ui::Ui & ui, ui::Rect r, size_t i);
    void draw_item(ui::Ui & ui, ui::Rect r);
    void draw_text(ui::Ui & ui, ui::Rect r);
    void draw_picture(ui::Ui & ui, ui::Rect r, float bottom);
    void draw_hints(ui::Ui & ui, ui::Rect r) const;

    void run(Action a);
    void select(size_t i);
    void move(int by);
    void filter(PickScope scope, std::string query, bool keep_selection = false);
    [[nodiscard]] bool        has_raw() const { return list.row() && !list.row()->item.raw.empty(); }
    [[nodiscard]] bool        shows_raw() const { return raw_ && has_raw(); }
    [[nodiscard]] const std::string & text() const { return shows_raw() ? list.row()->item.raw : list.row()->item.text; }

    const Preview & preview(const PickRow & row, int side);
    Task<>          load();

    enum class Reveal : uint8_t { none, row, top };
    using Key = std::pair<const PickRow *, int>;  // With the size of the picture.

    bool                   raw_ = false, focus_ = false, copied_ = false, loading_ = false;
    Reveal                 reveal_ = Reveal::none;
    Timer                  copied_end_;
    std::map<Key, Preview> previews_;
    std::vector<Key>       waiting_;
    Alive                  alive_;
    std::optional<std::pair<std::string, ui::TextBlock>> layout_;  // Of the text in the preview. A long text needs some milliseconds.
};

}  // namespace cex
