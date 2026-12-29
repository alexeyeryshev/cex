#include "text.hpp"

#include <CoreFoundation/CoreFoundation.h>

#include <algorithm>
#include <cstdlib>
#include <memory>
#include <span>
#include <unicode/uchar.h>

namespace cex {
namespace {

struct Release {
    void operator()(const void * p) const { CFRelease(p); }
};
using Str = std::unique_ptr<const __CFString, Release>;

bool ascii(std::string_view s) { return std::ranges::none_of(s, [](char c) { return static_cast<unsigned char>(c) >= 0x80; }); }

Str make(std::string_view s) {
    return Str(CFStringCreateWithBytes(nullptr, reinterpret_cast<const UInt8 *>(s.data()), static_cast<CFIndex>(s.size()), kCFStringEncodingUTF8, false));
}
std::string text_of(CFStringRef s) {
    const CFIndex n = CFStringGetLength(s);
    std::string   out(static_cast<size_t>(n) * 3 + 1, '\0');
    CFIndex       used = 0;
    CFStringGetBytes(s, { 0, n }, kCFStringEncodingUTF8, '?', false, reinterpret_cast<UInt8 *>(out.data()), static_cast<CFIndex>(out.size()), &used);
    out.resize(static_cast<size_t>(used));
    return out;
}
template <class F> std::string change(std::string_view s, F && change_in_place) {
    const Str source = make(s);
    if (!source) return std::string(s);
    const std::unique_ptr<__CFString, Release> m(CFStringCreateMutableCopy(nullptr, 0, source.get()));
    change_in_place(m.get());
    return text_of(m.get());
}

// A search in Hex finds the emoji that are newer than its tables (Unicode 6.1), so Cex finds them too.
bool is_new_symbol(UTF32Char c) {
    UVersionInfo age;
    u_charAge(static_cast<UChar32>(c), age);
    return age[0] > 6 || (age[0] == 6 && age[1] > 1);
}
std::string fold_ascii(std::string_view s) {
    std::string out;
    out.reserve(s.size() + 2);
    bool gap = true;
    for (const char c : s) {
        if (is_alnum(c)) {
            if (std::exchange(gap, false)) out += ' ';
            out += lower_ascii(c);
        } else {
            gap = true;
        }
    }
    if (!out.empty()) out += ' ';
    return out;
}

}  // namespace

std::string_view trim_end(std::string_view s, std::u32string_view unwanted) {
    size_t end = 0;
    for (size_t i = 0; i < s.size();)
        if (!unwanted.contains(next_char(s, i))) end = i;
    return s.substr(0, end);
}
std::string lower_ascii(std::string_view s) {
    std::string out(s);
    for (char & c : out) c = lower_ascii(c);
    return out;
}
std::string lower(std::string_view s) {
    return ascii(s) ? lower_ascii(s) : change(s, [](CFMutableStringRef m) { CFStringLowercase(m, nullptr); });
}
std::string upper(std::string_view s) {
    if (!ascii(s)) return change(s, [](CFMutableStringRef m) { CFStringUppercase(m, nullptr); });
    std::string out(s);
    for (char & c : out) c = upper_ascii(c);
    return out;
}

size_t find_ascii(std::string_view hay, std::string_view needle, size_t from) {
    if (needle.empty()) return from <= hay.size() ? from : std::string_view::npos;
    for (size_t i = from; i + needle.size() <= hay.size(); ++i)
        if (equal_ascii(hay.substr(i, needle.size()), needle)) return i;
    return std::string_view::npos;
}

std::string replace_all(std::string_view s, std::string_view from, std::string_view to) {
    if (from.empty()) return std::string(s);
    std::string out;
    size_t      at = 0;
    for (size_t hit; (hit = s.find(from, at)) != std::string_view::npos; at = hit + from.size()) (out += s.substr(at, hit - at)) += to;
    return out += s.substr(at);
}

std::vector<std::string_view> split(std::string_view s, char separator) {
    std::vector<std::string_view> out;
    size_t                        at = 0;
    for (size_t hit; (hit = s.find(separator, at)) != std::string_view::npos; at = hit + 1) out.push_back(s.substr(at, hit - at));
    out.push_back(s.substr(at));
    return out;
}
std::vector<std::string_view> split_words(std::string_view s) {
    std::vector<std::string_view> out;
    for (size_t i = 0; i < s.size();) {
        while (i < s.size() && is_space(s[i])) ++i;
        const size_t start = i;
        while (i < s.size() && !is_space(s[i])) ++i;
        if (i > start) out.push_back(s.substr(start, i - start));
    }
    return out;
}

char32_t next_char(std::string_view s, size_t & i) {
    const auto     at    = [&](size_t k) { return static_cast<unsigned char>(s[k]); };
    const unsigned first = at(i++);
    if (first < 0x80) return first;
    const int n = first >= 0xF0 && first < 0xF5 ? 3 : first >= 0xE0 && first < 0xF0 ? 2 : first >= 0xC2 && first < 0xE0 ? 1 : 0;
    char32_t  c = first & (0x3Fu >> n);
    if (n == 0 || i + static_cast<size_t>(n) > s.size()) return 0xFFFD;
    for (int k = 0; k < n; ++k) {
        const unsigned b = at(i + static_cast<size_t>(k));
        if ((b & 0xC0) != 0x80) return 0xFFFD;
        c = c << 6 | (b & 0x3F);
    }
    if ((n == 2 && (c < 0x800 || (c >= 0xD800 && c < 0xE000))) || (n == 3 && (c < 0x10000 || c > 0x10FFFF))) return 0xFFFD;
    i += static_cast<size_t>(n);
    return c;
}
char32_t char_before(std::string_view s, size_t i) {
    if (i == 0) return 0;
    size_t at = i - 1;
    while (at > 0 && i - at < 4 && (static_cast<unsigned char>(s[at]) & 0xC0) == 0x80) --at;
    return next_char(s, at);
}
void append(std::string & o, char32_t c) {
    const auto put = [&](char32_t b) { o += static_cast<char>(b); };
    if (c < 0x80) put(c);
    else if (c < 0x800) put(0xC0 | c >> 6), put(0x80 | (c & 63));
    else if (c < 0x10000) put(0xE0 | c >> 12), put(0x80 | (c >> 6 & 63)), put(0x80 | (c & 63));
    else put(0xF0 | c >> 18), put(0x80 | (c >> 12 & 63)), put(0x80 | (c >> 6 & 63)), put(0x80 | (c & 63));
}
bool is_letter(char32_t c) {
    return c < 0x80 ? is_alpha(static_cast<char>(c)) : CFCharacterSetIsLongCharacterMember(CFCharacterSetGetPredefined(kCFCharacterSetLetter), c);
}
bool valid_utf8(std::string_view s) {
    for (size_t i = 0; i < s.size();) {
        const size_t start = i;
        if (next_char(s, i) == 0xFFFD && s.substr(start, 3) != "\xEF\xBF\xBD") return false;
    }
    return true;
}
std::string repair_utf8(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size();) append(out, next_char(s, i));
    return out;
}
size_t count_chars(std::string_view s) {
    return static_cast<size_t>(std::ranges::count_if(s, [](char c) { return (static_cast<unsigned char>(c) & 0xC0) != 0x80; }));
}
std::string_view cut(std::string_view s, size_t bytes) {
    if (s.size() <= bytes) return s;
    while (bytes > 0 && (static_cast<unsigned char>(s[bytes]) & 0xC0) == 0x80) --bytes;
    return s.substr(0, bytes);
}
std::string one_line(std::string_view s, size_t max_chars) {
    const std::string line  = join(split_words(s), " ");
    size_t            count = 0;
    for (size_t i = 0; i < line.size();) {
        const size_t start = i;
        next_char(line, i);
        if (++count > max_chars) return std::string(trim(std::string_view(line).substr(0, start))) + "…";
    }
    return line;
}

uint32_t count_words(std::string_view text) {
    uint32_t n   = 0;
    bool     gap = true;
    for (const char c : text) {
        n += gap && !is_space(c);
        gap = is_space(c);
    }
    return n;
}

std::string fold(std::string_view s) {
    if (ascii(s)) return fold_ascii(s);
    const Str source = make(s);
    if (!source) return fold_ascii(s);  // Not valid UTF-8.
    const std::unique_ptr<__CFString, Release> m(CFStringCreateMutableCopy(nullptr, 0, source.get()));
    CFStringFold(m.get(), kCFCompareCaseInsensitive | kCFCompareDiacriticInsensitive, nullptr);
    const CFIndex        n = CFStringGetLength(m.get());
    std::vector<UniChar> units(static_cast<size_t>(n)), words;
    CFStringGetCharacters(m.get(), { 0, n }, units.data());
    const CFCharacterSetRef alnum = CFCharacterSetGetPredefined(kCFCharacterSetAlphaNumeric);
    enum : uint8_t { gap, word, symbol } last = gap;
    for (size_t i = 0; i < units.size(); ++i) {
        const bool pair = CFStringIsSurrogateHighCharacter(units[i]) && i + 1 < units.size() && CFStringIsSurrogateLowCharacter(units[i + 1]);
        const UTF32Char c = pair ? CFStringGetLongCharacterForSurrogatePair(units[i], units[i + 1]) : units[i];
        const auto kind = CFCharacterSetIsLongCharacterMember(alnum, c) ? word : is_new_symbol(c) ? symbol : gap;
        if (kind != gap && kind != last) words.push_back(' ');
        if (kind != gap) words.append_range(std::span(units).subspan(i, pair ? 2 : 1));
        last = kind;
        i += pair;
    }
    if (words.empty()) return {};
    words.push_back(' ');
    return text_of(Str(CFStringCreateWithCharacters(nullptr, words.data(), static_cast<CFIndex>(words.size()))).get());
}

std::optional<double> parse_double(std::string_view s) {
    // libc++ has `from_chars` for double only on macOS 26 and later, so copy the number for `strtod`.
    const std::string copy(s);
    char *            end = nullptr;
    const double      d   = std::strtod(copy.c_str(), &end);
    return !copy.empty() && !is_space(copy[0]) && end == copy.c_str() + copy.size() ? std::optional(d) : std::nullopt;
}
std::optional<double> parse_decimal(std::string_view s) { return s.find_first_not_of("-.0123456789") == s.npos ? parse_double(s) : std::nullopt; }

}  // namespace cex
