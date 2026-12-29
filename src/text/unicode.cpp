#include "unicode.hpp"

#include <algorithm>
#include <unicode/uchar.h>

namespace cex {

CharKind kind_of(char32_t c) {
    if (c < 0x80) {
        const char a = static_cast<char>(c);
        return is_alpha(a) ? CharKind::letter : is_digit(a) ? CharKind::number : is_space(a) ? CharKind::space : CharKind::other;
    }
    const auto category = U_GET_GC_MASK(static_cast<UChar32>(c));
    return category & U_GC_L_MASK ? CharKind::letter : category & U_GC_N_MASK ? CharKind::number : u_isUWhiteSpace(static_cast<UChar32>(c)) ? CharKind::space : CharKind::other;
}
bool is_alnum(char32_t c) {
    if (c < 0x80) return is_alnum(static_cast<char>(c));
    return u_isUAlphabetic(static_cast<UChar32>(c)) || kind_of(c) == CharKind::number;
}
bool is_space(char32_t c) { return kind_of(c) == CharKind::space; }
char32_t fold_case(char32_t c) {
    return c < 0x80 ? static_cast<char32_t>(lower_ascii(static_cast<char>(c))) : static_cast<char32_t>(u_foldCase(static_cast<UChar32>(c), U_FOLD_CASE_DEFAULT));
}
bool equal_folded(std::string_view a, std::string_view b) {
    size_t i = 0, k = 0;
    while (i < a.size() && k < b.size())
        if (fold_case(next_char(a, i)) != fold_case(next_char(b, k))) return false;
    return i == a.size() && k == b.size();
}
std::string folded(std::string_view s) {
    std::string key;
    key.reserve(s.size());
    for (size_t i = 0; i < s.size();) append(key, fold_case(next_char(s, i)));
    return key;
}
bool one_of(std::string_view word, std::span<const std::string_view> list) {
    return std::ranges::any_of(list, [&](std::string_view w) { return equal_ascii(w, word); });
}
char32_t previous_char(std::string_view s, size_t & i) {
    const size_t end = i--;
    while (i > 0 && end - i < 4 && (static_cast<unsigned char>(s[i]) & 0xC0) == 0x80) --i;
    size_t         at = i;
    const char32_t c  = next_char(s, at);
    if (at == end) return c;
    i = end - 1;  // A damaged byte is one character.
    return 0xFFFD;
}

std::string_view trim_start(std::string_view s, bool (*unwanted)(char32_t)) {
    for (size_t i = 0, start = 0; i < s.size(); start = i)
        if (!unwanted(next_char(s, i))) return s.substr(start);
    return s.substr(s.size());
}
std::string_view trim_end(std::string_view s, bool (*unwanted)(char32_t)) {
    for (size_t i = s.size(), end = i; i > 0; end = i)
        if (!unwanted(previous_char(s, i))) return s.substr(0, end);
    return s.substr(0, 0);
}

}  // namespace cex
