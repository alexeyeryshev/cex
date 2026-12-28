#include "diff.hpp"

#include "../base/text.hpp"

#include <algorithm>
#include <mdspan>

namespace cex {

std::vector<DiffWord> word_diff(std::string_view before, std::string_view after) {
    const auto words = [](std::string_view s) {
        auto w = split_words(s);
        if (w.size() > 1000) w.resize(1000);
        return w;
    };
    const auto a = words(before), b = words(after);
    // same[i, j]: how many words the rest of `a` from i and the rest of `b` from j have in common, in the same order.
    std::vector<uint16_t> cells((a.size() + 1) * (b.size() + 1));
    const std::mdspan     same(cells.data(), a.size() + 1, b.size() + 1);
    for (size_t i = a.size(); i-- > 0;)
        for (size_t j = b.size(); j-- > 0;) same[i, j] = a[i] == b[j] ? static_cast<uint16_t>(same[i + 1, j + 1] + 1) : std::max(same[i + 1, j], same[i, j + 1]);

    std::vector<DiffWord> out;
    out.reserve(a.size() + b.size());
    for (size_t i = 0, j = 0; i < a.size() || j < b.size();) {
        if (i < a.size() && j < b.size() && a[i] == b[j]) out.push_back({ Change::same, a[i++] }), ++j;
        else if (j == b.size() || (i < a.size() && same[i + 1, j] >= same[i, j + 1])) out.push_back({ Change::removed, a[i++] });
        else out.push_back({ Change::added, b[j++] });
    }
    return out;
}

}  // namespace cex
