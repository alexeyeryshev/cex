#include "find.hpp"

#include "../base/text.hpp"

#include <ranges>

namespace cex {
using namespace ui;

namespace {
constexpr float  kStep = 38;
constexpr size_t kShown = 7, kMost = 40;
constexpr Font   kDetail{ .size = size::micro };

// Shortens the text without a separator before the "…".
std::string fit(std::string_view text, float width) {
    if (text_width(text, kDetail) <= width) return std::string(text);
    const auto shorter = [&](std::string_view s) { return s.substr(0, cut(s, s.size() - 1).size()); };
    while (!text.empty() && text_width(std::string(text) + "…", kDetail) > width) text = shorter(text);
    while (!text.empty() && (is_space(text.back()) || text.back() == '-' || text.back() == '|' || text.ends_with("·"))) text = shorter(text);
    return std::string(text) + "…";
}
}  // namespace

int find_score(const Findable & item, std::string_view query) {
    const std::string wanted = lower(trim(query)), title = lower(item.title), more = lower(item.detail + " " + item.keywords);
    if (wanted.empty()) return 10;
    if (title == wanted) return 100;
    if (title.starts_with(wanted)) return 80;
    if (title.contains(wanted)) return 55;
    if (more.contains(wanted)) return 30;
    return std::ranges::all_of(split_words(wanted), [&](std::string_view w) { return title.contains(w) || more.contains(w); }) ? 25 : 0;
}

void FindSheet::search() {
    std::vector<std::pair<int, FindRow>> found;
    for (const FindRow & r : rows)
        if (const int score = find_score(r.item, query)) found.emplace_back(score + r.rank, r);
    // A page looks into the whole text of its data. The list shows only the beginning, so the score can miss the match.
    std::vector<FindRow> more;
    data(query, more);
    for (FindRow & r : more) found.emplace_back(std::max(find_score(r.item, query), 25) + r.rank, std::move(r));
    if (!trim(query).empty()) std::ranges::stable_sort(found, std::greater(), &std::pair<int, FindRow>::first);
    hits.clear();
    for (auto & [_, r] : found | std::views::take(kMost)) hits.push_back(std::move(r));
    selected = 0;
}

FindSheet::Result FindSheet::draw(Ui & ui) {
    const auto [w, h] = ui.size();
    const auto  rows_shown = [&] { return hits.empty() ? 2 : std::min(hits.size(), kShown); };
    const float highest = std::min(356.f, std::max(h - 64, 220.f)), rows_h = static_cast<float>(rows_shown()) * kStep;
    // The top stays in its place when the number of the rows changes.
    const float   width = std::min(468.f, std::max(w - 48, 280.f));
    const Rect    card{ std::floor((w - width) / 2), std::floor(std::max((h - highest) * 0.34f, 28.f)), width, std::min(90 + rows_h, highest) };
    const Theme & t = ui.theme();
    Canvas &      c = ui.canvas();
    Result        result = Result::open;
    const bool    outside = ui.sheet(card, [&] {
        const FieldResult field = sheet_field(ui, card, "magnifyingglass", query, "Search panes, actions, history, captures, meetings…");
        if (field.changed) search();
        const int step = ui.key(key::down) || ui.key(key::tab) ? 1 : ui.key(key::up) || ui.key(key::tab, mod::shift) ? -1 : 0;
        selected       = std::clamp(selected + step, 0, std::max(static_cast<int>(hits.size()) - 1, 0));
        if ((field.submitted || ui.key(key::enter)) && !hits.empty()) result = Result::chosen;
        if (field.cancelled) result = Result::closed;

        const Rect list{ card.x, card.y + 54, card.w, card.h - 90 };
        if (hits.empty()) c.text(list, "No matches", {}, t.text3, Align::center);
        const auto    by_query = ui.scope(query);  // A new query starts at the top.
        ScrollState & scroll   = ui.scroll_area(list, [&](Rect r) {
            for (int i = 0; const FindRow & hit : hits) {
                const Rect  row{ r.x + 8, r.y + static_cast<float>(i) * kStep, r.w - 16, kStep - 2 };
                const bool  on    = i == selected;
                const Touch touch = ui.touch(row, { .label = hit.item.title, .value = hit.item.detail, .role = "row" });
                if (touch.clicked) selected = i, result = Result::chosen;
                ++i;
                if (!c.shows(row)) continue;
                if (on || touch.hover) c.fill(row, on ? t.list_selection : t.row_hover, 8);
                c.symbol({ row.x + 10, row.y + 10, 16, 16 }, hit.item.symbol, 13, on ? t.accent_ink : t.text2, Weight::medium);
                // A long title takes room from the detail, but not all of it.
                const Font  font{ .weight = on ? Weight::medium : Weight::regular };
                const float inner = row.w - 44, need = text_width(hit.item.detail, kDetail) + 1;
                const float detail = std::clamp(inner - text_width(hit.item.title, font) - 16, std::min(need, 132.f), need);
                c.text({ row.x + 34, row.y, inner - detail - 16, row.h + 1 }, hit.item.title, font, t.text);
                c.text({ row.x + 10, row.y, row.w - 20, row.h + 1 }, fit(hit.item.detail, detail), kDetail, on ? t.text2 : t.text3, Align::right);
            }
            return static_cast<float>(hits.size()) * kStep;
        });
        if (step) scroll.reveal(static_cast<float>(selected) * kStep, static_cast<float>(selected + 1) * kStep, 0);
        sheet_hint(ui, card, "↑/↓ Navigate   Return Open   Esc Close");
    });
    if (outside) result = Result::closed;
    if (result == Result::open && rows_h == static_cast<float>(rows_shown()) * kStep) ui.redraw_sheet(card);
    return result;
}

}  // namespace cex
