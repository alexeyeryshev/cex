// UTF-8 text helpers. Functions with `ascii` in the name leave all other characters unchanged.
#pragma once
#include <charconv>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace cex {

constexpr bool is_space(char c) { return c == ' ' || (c >= '\t' && c <= '\r'); }
constexpr bool is_digit(char c) { return c >= '0' && c <= '9'; }
constexpr bool is_alpha(char c) { return (c | 32) >= 'a' && (c | 32) <= 'z'; }
constexpr bool is_alnum(char c) { return is_digit(c) || is_alpha(c); }
constexpr char lower_ascii(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c | 32) : c; }
constexpr char upper_ascii(char c) { return c >= 'a' && c <= 'z' ? static_cast<char>(c & ~32) : c; }

constexpr std::string_view trim(std::string_view s) {
    while (!s.empty() && is_space(s.front())) s.remove_prefix(1);
    while (!s.empty() && is_space(s.back())) s.remove_suffix(1);
    return s;
}
std::string_view trim_end(std::string_view s, std::u32string_view unwanted);  // Removes these characters at the end.
constexpr bool equal_ascii(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i)
        if (lower_ascii(a[i]) != lower_ascii(b[i])) return false;
    return true;
}
constexpr bool starts_ascii(std::string_view s, std::string_view prefix) { return s.size() >= prefix.size() && equal_ascii(s.substr(0, prefix.size()), prefix); }
constexpr bool ends_ascii(std::string_view s, std::string_view suffix) { return s.size() >= suffix.size() && equal_ascii(s.substr(s.size() - suffix.size()), suffix); }

std::string lower_ascii(std::string_view s);
std::string lower(std::string_view s);  // All scripts.
std::string upper(std::string_view s);
// Searches without case. Returns npos if there is no match.
size_t      find_ascii(std::string_view hay, std::string_view needle, size_t from = 0);
std::string replace_all(std::string_view s, std::string_view from, std::string_view to);
std::vector<std::string_view> split(std::string_view s, char separator);        // Keeps empty parts.
std::vector<std::string_view> split_words(std::string_view s);                  // At white space.
template <class Range> std::string join(Range && parts, std::string_view separator) {
    std::string out;
    bool        first = true;
    for (const auto & p : parts) {
        if (!first) out += separator;
        first = false;
        out += p;
    }
    return out;
}

// Reads the character at `i` and moves `i` past it. A damaged byte reads as U+FFFD.
char32_t    next_char(std::string_view s, size_t & i);
char32_t    char_before(std::string_view s, size_t i);  // 0 at the start.
void        append(std::string & out, char32_t c);
bool        is_letter(char32_t c);
bool        valid_utf8(std::string_view s);
std::string repair_utf8(std::string_view s);
size_t      count_chars(std::string_view s);
// The longest prefix of at most `bytes` bytes that does not cut a character.
std::string_view cut(std::string_view s, size_t bytes);
// One line for a list or a menu: joins white space, and ends with "…" after `max_chars` characters.
std::string one_line(std::string_view s, size_t max_chars);

uint32_t count_words(std::string_view text);  // At ASCII white space.
// Splits into words, removes case and diacritics, and joins the words: " like this ". The key of a history search.
std::string fold(std::string_view text);

template <class T> std::optional<T> parse_number(std::string_view s) {
    T          value{};
    const auto r = std::from_chars(s.data(), s.data() + s.size(), value);
    return r.ec == std::errc{} && r.ptr == s.data() + s.size() && !s.empty() ? std::optional(value) : std::nullopt;
}
// A number that a person types, also with a plus sign: "+5".
template <class T> std::optional<T> parse_typed(std::string_view s) { return parse_number<T>(s.size() > 1 && s[0] == '+' && is_digit(s[1]) ? s.substr(1) : s); }
std::optional<double> parse_double(std::string_view s);
std::optional<double> parse_decimal(std::string_view s);  // "-0.5", but not "1e3", "+1", "0x1", or "inf".

}  // namespace cex
