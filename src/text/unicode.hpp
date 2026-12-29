// Letters, digits, and case in all scripts. The tables belong to macOS and are always in memory.
#pragma once
#include "../base/text.hpp"

#include <span>

namespace cex {

enum class CharKind : uint8_t { letter, number, space, other };
CharKind kind_of(char32_t c);

bool     is_alnum(char32_t c);   // A letter or a digit of any script, or a mark that belongs to a letter.
bool     is_space(char32_t c);   // Also the spaces that are not ASCII.
char32_t fold_case(char32_t c);  // The same value for "É" and "é", and for the Kelvin sign and "k".
bool     equal_folded(std::string_view a, std::string_view b);
std::string folded(std::string_view s);  // The key of a text in a map without case. Equal keys: `equal_folded`.
// Reads the character before `i` and moves `i` to its start.
char32_t previous_char(std::string_view s, size_t & i);

// The text without the characters at its start, or at its end, that `unwanted` accepts.
std::string_view trim_start(std::string_view s, bool (*unwanted)(char32_t));
std::string_view trim_end(std::string_view s, bool (*unwanted)(char32_t));
bool one_of(std::string_view word, std::span<const std::string_view> list);  // Without case, for ASCII words.
inline std::string_view trim_spaces(std::string_view s) { return trim_end(trim_start(s, is_space), is_space); }  // `trim` knows only ASCII.

}  // namespace cex
