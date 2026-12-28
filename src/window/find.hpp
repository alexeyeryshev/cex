// The quick find (⌘K): one list of pages, settings, actions, and data.
#pragma once
#include "pane.hpp"

namespace cex {

struct FindRow {
    Findable item;
    Tab      tab = Tab::general;
    int      rank = 3;  // Of two equal matches, the higher rank comes first.
};

// How well the item matches the words. 0: not at all.
int find_score(const Findable & item, std::string_view query);

struct FindSheet {
    std::vector<FindRow>                                                 rows;  // Pages, settings, and actions.
    std::function<void(std::string_view query, std::vector<FindRow> &)> data;  // Adds what the pages find in their data.

    std::string          query = {};
    std::vector<FindRow> hits  = {};
    int                  selected = 0;

    void search();
    enum class Result : uint8_t { open, closed, chosen };  // `chosen`: the user opened the selected hit.
    Result draw(ui::Ui & ui);
};

}  // namespace cex
