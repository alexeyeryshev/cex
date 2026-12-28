// The words that the clean-up removed and added.
//
//     for (const auto & [change, word] : word_diff("um ship it now", "Ship it now."))   // -um -ship +Ship it -now +now.
#pragma once
#include <cstdint>
#include <string_view>
#include <vector>

namespace cex {

enum class Change : uint8_t { same, removed, added };
struct DiffWord {
    Change           change = Change::same;
    std::string_view word;  // In one of the two texts.
    bool             operator==(const DiffWord &) const = default;
};
// Compares the first 1,000 words of both texts.
std::vector<DiffWord> word_diff(std::string_view before, std::string_view after);

}  // namespace cex
