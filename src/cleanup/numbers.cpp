#include "numbers.hpp"

#include "words.hpp"

#include <algorithm>
#include <array>
#include <format>
#include <ranges>

namespace cex::cleanup {
namespace {

using namespace std::string_view_literals;
using std::format;

using Words   = std::span<const std::string>;
using Written = std::optional<std::string>;  // Empty if the words do not fit the rule.

// The written form, and the words for it. An empty form is the word itself.
using Table = std::span<const std::pair<std::string_view, std::string_view>>;
constexpr std::pair<std::string_view, std::string_view> kCurrencies[] = { { "$", "dollar dollars buck bucks" }, { "€", "euro euros" }, { "£", "pound pounds" } };
constexpr std::pair<std::string_view, std::string_view> kUnits[] = {
    { "", "millisecond milliseconds ms second seconds minute minutes min hour hours hr hrs milligram milligrams mph" },
    { "s", "sec secs" }, { "min", "mins" },
    { "kg", "kilogram kilograms kilo kilos" }, { "g", "gram grams" }, { "lb", "pound pounds" }, { "oz", "ounce ounces" },
    { "mi", "mile miles" }, { "km", "kilometer kilometers kilometre kilometres" }, { "m", "meter meters metre metres" },
    { "cm", "centimeter centimeters" }, { "mm", "millimeter millimeters" }, { "ft", "foot feet" }, { "in", "inch inches" }, { "px", "pixel pixels" },
    { "B", "byte bytes" }, { "KB", "kilobyte kilobytes" }, { "MB", "megabyte megabytes meg megs" }, { "GB", "gigabyte gigabytes gig gigs" }, { "TB", "terabyte terabytes" },
    { "Hz", "hertz" }, { "kHz", "kilohertz" }, { "MHz", "megahertz" }, { "GHz", "gigahertz" },
    { "W", "watt watts" }, { "kW", "kilowatt kilowatts" }, { "V", "volt volts" }, { "A", "amp amps" },
};
constexpr std::pair<std::string_view, std::string_view> kSymbols[] = {
    { "@", "at" }, { ".", "dot period point" }, { "/", "slash" }, { "\\", "backslash" }, { ":", "colon" }, { "-", "dash hyphen minus" }, { "_", "underscore" },
    { "+", "plus" }, { "#", "hash pound" }, { "?", "question" }, { "=", "equals" }, { "&", "ampersand" }, { "~", "tilde" },
};
constexpr std::string_view kWebEndings = "com org net io dev ai co app edu gov ly gg xyz me uk ca de fr jp sh so to";

std::optional<std::string_view> look_up(Table table, std::string_view word) {
    for (const auto & [written, spoken] : table)
        if (find_word(spoken, word)) return written.empty() ? word : written;
    return {};
}
std::optional<std::string_view> symbol(std::string_view word) { return look_up(kSymbols, word); }

std::optional<uint64_t> scale(std::string_view w) {
    const auto i = find_word("thousand million billion", w);
    return i ? std::optional(std::array{ 1'000, 1'000'000, 1'000'000'000 }[*i]) : std::nullopt;
}
std::optional<uint64_t> ordinal(std::string_view w) {
    if (const auto i = find_word("first second third fourth fifth sixth seventh eighth ninth tenth eleventh twelfth thirteenth fourteenth fifteenth sixteenth seventeenth eighteenth nineteenth", w))
        return *i + 1;
    if (const auto i = find_word("twentieth thirtieth fortieth fiftieth sixtieth seventieth eightieth ninetieth", w)) return (*i + 2) * 10;
    return {};
}
bool is_number_word(std::string_view w) { return w == "hundred" || small_number(w) || tens(w) || scale(w) || ordinal(w); }
bool is_digits(std::string_view s) { return !s.empty() && std::ranges::all_of(s, [](char c) { return is_digit(c); }); }

// The words in lowercase and without marks. For a number, "twenty-one" is two words.
std::vector<std::string> plain_words(std::span<const std::string_view> tokens, bool of_number = false) {
    constexpr auto kQuotes = [](char32_t c) { return U"([{\"'“‘)]}”’`"sv.contains(c); };
    constexpr auto kStops  = [](char32_t c) { return U",.?!;:"sv.contains(c); };
    std::vector<std::string> out;
    for (const auto token : tokens) {
        auto word = lower(trim_end(trim_end(trim_start(token, kQuotes), kQuotes), kStops));
        if (const auto parts = split(word, '-'); of_number && parts.size() > 1 && std::ranges::all_of(parts, is_number_word)) out.insert(out.end(), parts.begin(), parts.end());
        else if (!word.empty()) out.push_back(std::move(word));
    }
    return out;
}

// --- Numbers ---

// "four oh one 7" is "4017".
Written spell_digits(Words words) {
    std::string out;
    for (const auto & w : words) {
        if (const auto n = w == "oh" ? 0 : small_number(w); n && *n < 10) out += static_cast<char>('0' + *n);
        else if (is_digits(w)) out += w;
        else return {};
    }
    return out;
}
bool is_spelled(Words words) {
    const auto digits = words.size() > 1 ? spell_digits(words) : Written();
    return digits && digits->size() == words.size();
}

// "1250" or "1,250".
std::optional<uint64_t> read_digits(std::string_view s) {
    const auto groups = split(s, ',');
    const bool valid  = groups.size() == 1 || (groups[0].size() <= 3 && std::ranges::all_of(groups | std::views::drop(1), [](auto g) { return g.size() == 3; }));
    return valid && std::ranges::all_of(groups, is_digits) ? parse_number<uint64_t>(join(groups, "")) : std::nullopt;
}

// "two hundred and five thousand", "twenty four hundred", or "5 million".
std::optional<uint64_t> whole_number(Words words) {
    if (words.empty() || is_spelled(words)) return {};
    if (words.size() == 1 && is_digit(words[0][0])) return read_digits(words[0]);
    enum { nothing, digits, one, teen, ten, hundred, thousands } last = nothing;
    uint64_t total = 0, part = 0;  // `part` is the number before the next "thousand" or "million".
    for (const auto & w : words) {
        if (w == "and") {
            if (last != hundred && last != thousands) return {};
        } else if (is_digits(w)) {
            const auto n = parse_number<uint64_t>(w);
            if (last != nothing || !n || *n > 1'000'000'000) return {};
            part = *n, last = digits;
        } else if (const auto small = small_number(w)) {
            if (last == digits || last == one || last == teen || (last == ten && *small >= 10)) return {};
            part += *small, last = *small < 10 ? one : teen;
        } else if (const auto n = tens(w)) {
            if (last != nothing && last != hundred && last != thousands) return {};
            part += *n, last = ten;
        } else if (w == "hundred") {
            if (last == hundred || part > 99) return {};
            part = std::max<uint64_t>(part, 1) * 100, last = hundred;
        } else if (const auto factor = scale(w)) {
            if (last == thousands) return {};
            total += std::max<uint64_t>(part, 1) * *factor, part = 0, last = thousands;
        } else {
            return {};
        }
    }
    return total + part;
}

struct Number {
    std::string sign, digits;  // "-" and "2.5".
    [[nodiscard]] std::string text() const { return sign + digits; }
    [[nodiscard]] bool        is_whole() const { return !digits.contains('.'); }
};
// "minus two point five".
std::optional<Number> read_number(Words words) {
    Number n;
    if (words.size() > 1 && (words[0] == "minus" || words[0] == "negative")) n.sign = "-", words = words.subspan(1);
    if (words.size() == 1 && words[0].contains('.')) {
        const std::string_view w = words[0];
        const size_t           dot = w.find('.');
        if (!read_digits(w.substr(0, dot)) || !is_digits(w.substr(dot + 1))) return {};
        return n.digits = replace_all(w, ",", ""), n;
    }
    const auto point = static_cast<size_t>(std::ranges::find(words, "point") - words.begin());
    const auto whole = point == 0 && words.size() > 1 ? 0 : whole_number(words.first(point));
    if (!whole) return {};
    n.digits = std::to_string(*whole);
    if (point < words.size()) {
        const auto fraction = spell_digits(words.subspan(point + 1));
        if (!fraction || fraction->empty()) return {};
        n.digits += "." + *fraction;
    }
    return n;
}
std::string with_commas(std::string digits) {
    for (size_t i = digits.size(); i > 3;) digits.insert(i -= 3, 1, ',');
    return digits;
}

// "two thirty p m", "fourteen thirty hours", or "seven o'clock".
Written clock_time(Words words) {
    const auto drop_last = [&](size_t n) { words = words.first(words.size() - n); };
    if (words.size() < 2) return {};
    std::string_view half;
    const auto &     last = words.back(), & earlier = words[words.size() - 2];
    if (find_word("am a.m pm p.m", last)) half = last[0] == 'a' ? " am" : " pm", drop_last(1);
    else if (words.size() > 2 && last == "m" && (earlier == "a" || earlier == "p")) half = earlier == "a" ? " am" : " pm", drop_last(2);
    const bool anchored = find_word("hours local utc gmt", words.back()).has_value();
    if (anchored) drop_last(1);
    if (words.empty()) return {};

    const size_t of_hour = words.size() > 2 && words[0] == "twenty" && find_word("one two three", words[1]) ? 2 : 1;
    const auto   hour    = whole_number(words.first(of_hour));
    const auto   minutes = words.subspan(of_hour);
    if (!hour || *hour > 23) return {};
    const bool half_day = *hour >= 1 && *hour <= 12;
    if (minutes.size() == 1 && (minutes[0] == "o'clock" || minutes[0] == "o’clock")) return half_day ? Written(format("{}:00{}", *hour, half)) : Written();
    if (!half.empty() && !half_day) return {};
    if (minutes.empty()) return half.empty() ? Written() : format("{}{}", *hour, half);
    if (half.empty() && !anchored && (*hour == 19 || *hour == 20)) return {};  // "nineteen forty five" is a year.

    const bool oh      = minutes.size() == 2 && minutes[0] == "oh";
    const bool written = minutes.size() == 1 && minutes[0].size() == 2 && is_digits(minutes[0]);
    const auto minute  = whole_number(minutes.subspan(oh ? 1 : 0));
    if (!minute || *minute > 59) return {};
    if (oh ? half.empty() || *minute < 1 || *minute > 9 : *minute < 10 && !written) return {};
    return format("{}:{:02}{}", *hour, *minute, half);
}

Written write_number(std::span<const std::string_view> tokens) {
    const auto all = plain_words(tokens, true);
    if (all.empty() || (all.size() == 1 && all[0].find_first_of("0123456789") != std::string::npos)) return {};  // "1,250" has its digits already.
    const Words  words(all), start = words.first(words.size() - 1);
    const auto & last = words.back();

    if (last == "cent" || last == "cents") {  // "forty two dollars and fifty cents"
        const auto at = static_cast<size_t>(std::ranges::find_if(start, [](const auto & w) { return look_up(kCurrencies, w).has_value(); }) - start.begin());
        if (at > 0 && at + 1 < start.size()) {
            const auto whole = whole_number(words.first(at)), cents = whole_number(start.subspan(at + (start[at + 1] == "and" ? 2 : 1)));
            if (whole && cents && *cents < 100) return format("{}{}.{:02}", *look_up(kCurrencies, start[at]), with_commas(std::to_string(*whole)), *cents);
        }
    }
    const auto value = read_number(start);
    if (const auto currency = look_up(kCurrencies, last); currency && value) return format("{}{}{}", value->sign, *currency, value->is_whole() ? with_commas(value->digits) : value->digits);
    if (value && (last == "percent" || last == "percentage")) return value->text() + "%";
    if (auto time = clock_time(words)) return time;
    if (const auto n = ordinal(last)) {
        const auto before = start.empty() ? 0 : whole_number(start);
        if (before) return format("{}{}", *before + *n, *n == 1 ? "st" : *n == 2 ? "nd" : *n == 3 ? "rd" : "th");
    }
    if (value && value->is_whole() && (last == "k" || last == "grand")) return value->text() + "k";
    if (is_spelled(words)) return spell_digits(words);
    if (words.size() > 2 && start.back() == "oh") {  // "twenty oh four" is 2004.
        const auto before = whole_number(start.first(start.size() - 1));
        const auto digit  = spell_digits(words.last(1));
        if (before && *before >= 10 && *before <= 99 && digit && digit->size() == 1) return format("{}0{}", *before, *digit);
    }
    const auto number = read_number(words);
    return number ? Written(number->text()) : Written();
}

Written write_unit(std::span<const std::string_view> tokens) {
    const auto  all = plain_words(tokens, true);
    const Words words(all);
    if (words.size() < 2) return {};
    const auto & last = words.back(), & earlier = words[words.size() - 2];
    if ((last == "fahrenheit" || last == "celsius") && (earlier == "degree" || earlier == "degrees")) {
        const auto number = read_number(words.first(words.size() - 2));
        return number ? Written(number->text() + (last == "celsius" ? " °C" : " °F")) : Written();
    }
    const auto unit   = look_up(kUnits, last);
    const auto number = read_number(words.first(words.size() - 1));
    if (!unit || !number) return {};
    // "twenty second" is the start of "twenty second street".
    if (find_word("second minute hour milligram", last) && number->is_whole() && number->text() != "1") return {};
    return format("{} {}", number->text(), *unit);
}

// --- Addresses and code ---

std::string join_symbols(Words words, bool code) {
    std::string out;
    for (size_t i = 0; i < words.size(); ++i) {
        const std::string_view word = words[i], next = i + 1 < words.size() ? std::string_view(words[i + 1]) : "";
        if (word == "forward" && next == "slash") out += '/', ++i;
        else if (next == "colon" && (word == "colon" || (code && word == "double"))) out += "::", ++i;
        else if (code && word == "fat" && next == "arrow") out += "=>", ++i;
        else if (code && word == "arrow") out += "->";
        else out += symbol(word).value_or(word);
    }
    return out;
}

Written write_email(Words words) {
    const auto name = std::ranges::subrange(words.begin(), std::ranges::find(words, "at"));  // The words before "at".
    // Two words without a symbol between them are not a name: "be ops at northwind.io".
    if (name.empty() || (name.end() != words.end() && std::ranges::adjacent_find(name, [](const auto & a, const auto & b) { return !symbol(a) && !symbol(b); }) != name.end())) return {};
    auto         address = join_symbols(words, false);
    const size_t at = address.find('@'), dot = address.rfind('.');
    if (at == 0 || at == address.npos || address.rfind('@') != at || dot == address.npos || dot < at) return {};
    const auto ending = std::string_view(address).substr(dot + 1);
    return count_chars(ending) >= 2 && trim_end(ending, [](char32_t c) { return kind_of(c) == CharKind::letter; }).empty() ? Written(std::move(address)) : Written();
}

Written write_url(Words words) {
    auto       address = join_symbols(words, false);
    const auto host    = std::string_view(address).substr(0, address.find('/'));
    if (address.starts_with("http://") || address.starts_with("https://") || address.starts_with("www.")) return address;
    const size_t dot = host.rfind('.');
    if (dot == 0 || dot == host.npos || !is_alnum(host[dot - 1]) || !find_word(kWebEndings, host.substr(dot + 1))) return {};
    return host.size() < address.size() || std::ranges::contains(words, "dot") ? Written(std::move(address)) : Written();
}

Written write_code(Words words) {
    if (std::ranges::any_of(words, [](const auto & w) { return symbol(w) || w == "forward" || w == "arrow"; })) {
        auto code = join_symbols(words, true);
        return code.find_first_of("_/-.:@#=~+") == code.npos ? Written() : Written(std::move(code));
    }
    const auto is_name = [](std::string_view w) { return !is_digit(w[0]) && std::ranges::all_of(w, [](char c) { return is_digit(c) || (c >= 'a' && c <= 'z'); }); };
    if (words.size() < 2 || words.size() > 6 || !std::ranges::all_of(words, is_name)) return {};
    std::string out = words[0];  // "use state" is "useState".
    for (const std::string_view w : words.subspan(1)) (out += upper_ascii(w[0])) += w.substr(1);
    return out;
}

}  // namespace

std::optional<uint64_t> small_number(std::string_view w) {
    return find_word("zero one two three four five six seven eight nine ten eleven twelve thirteen fourteen fifteen sixteen seventeen eighteen nineteen", w);
}
std::optional<uint64_t> tens(std::string_view w) {
    const auto i = find_word("twenty thirty forty fifty sixty seventy eighty ninety", w);
    return i ? std::optional((*i + 2) * 10) : std::nullopt;
}
bool is_amount(std::string_view w) { return look_up(kUnits, w) || look_up(kCurrencies, w); }

std::optional<std::string> write_spoken(Spoken kind, std::span<const std::string_view> words) {
    if (words.empty()) return {};
    std::vector<std::string_view> cores(words.begin(), words.end());
    // The marks before the first word and after the last word. A word that has only marks stays.
    auto       core = trim_start(cores.front(), [](char32_t c) { return U"([{\"“‘—–"sv.contains(c); });
    const auto lead = core.empty() ? "" : cores.front().substr(0, cores.front().size() - core.size());
    if (!core.empty()) cores.front() = core;
    core            = trim_end(cores.back(), [](char32_t c) { return U",.?!:;)]}”’\""sv.contains(c); });
    const auto tail = core.empty() ? "" : cores.back().substr(core.size());
    if (!core.empty()) cores.back() = core;

    const auto written = kind == Spoken::number ? write_number(cores)
                         : kind == Spoken::unit ? write_unit(cores)
                         : kind == Spoken::email ? write_email(plain_words(cores))
                         : kind == Spoken::url   ? write_url(plain_words(cores))
                                                 : write_code(plain_words(cores));
    return written ? Written(format("{}{}{}", lead, *written, tail)) : Written();
}

}  // namespace cex::cleanup
