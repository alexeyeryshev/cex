#include "words.hpp"
#include "numbers.hpp"

#include <algorithm>
#include <format>
#include <ranges>

namespace cex::cleanup {
namespace {

using namespace std::string_view_literals;

constexpr std::string_view kMailEndings = "com org net io dev ai co app edu gov ly gg xyz me uk ca de fr jp us au eu nl ch se nz in br es it info biz";

struct Word {
    std::string_view text, lead, core, tail;  // "(v24)," has the lead "(", the core "v24", and the tail "),".
    bool             near = false;            // Only one space is between this word and the word before it.
};
// The first word of the text, at the spaces of all scripts. The text loses it.
std::string_view take_word(std::string_view & text) {
    text            = trim_start(text, is_space);
    const auto word = text.substr(0, text.size() - trim_start(text, [](char32_t c) { return !is_space(c); }).size());
    text.remove_prefix(word.size());
    return word;
}
bool opens(char32_t c) { return U"([{\"'“‘`"sv.contains(c); }
std::vector<Word> words_of(std::string_view text) {
    std::vector<Word> words;
    for (auto word = take_word(text); !word.empty(); word = take_word(text)) {
        const auto inner = trim_start(word, opens);
        const auto core  = trim_end(inner, [](char32_t c) { return closes(c) || U",.?!;:`"sv.contains(c); });
        const bool near  = !words.empty() && word.data() == words.back().text.data() + words.back().text.size() + 1 && word.data()[-1] == ' ';
        words.push_back({ word, word.substr(0, word.size() - inner.size()), core, inner.substr(core.size()), near });
    }
    return words;
}

struct Change {
    std::string_view old;  // A part of the text.
    std::string      with;
};
using Changes = std::vector<Change>;  // In the order of the text.

std::string_view from_to(std::string_view first, std::string_view last) { return { first.data(), last.data() + last.size() }; }
void             change(std::string & text, const Changes & changes) {
    if (changes.empty()) return;
    std::string  out;
    const char * from = text.data(), * const end = from + text.size();
    for (const auto & [old, with] : changes) {
        out.append(from, old.data()) += with;
        from = old.data() + old.size();
    }
    text = out.append(from, end);
}

// --- Clock times: "at 2.30", "at 1430", and "from 09 to 10, 30" ---

Changes find_times(std::string_view text) {
    const auto words = words_of(text);
    // Also without a mark of the text before it: "]at".
    const auto word  = [&](size_t i) { return i < words.size() ? lower_ascii(trim_start(words[i].core, [](char32_t c) { return opens(c) || closes(c); })) : std::string(); };
    // The word `n` places before the word `i`. A word of the last sentence does not count.
    const auto before = [&](size_t i, size_t n) { return i >= n && !ends_sentence(words[i - 1].text) ? word(i - n) : std::string(); };

    const auto is_lead   = [](std::string_view w) { return find_word("at by around until till til before after from between", w).has_value(); };
    const auto of_amount = [](std::string_view w) {
        return find_word("priced trading trades traded valued sold selling costs cost rated capped pegged peaked pinned locked measured clocked benchmarked stayed", w).has_value();
    };
    const auto counts    = [](std::string_view w) {
        return is_amount(w) || find_word("percent percentage per times x a an each apiece points point gb mb kb tb ms ns us ghz mhz khz hz fps db px rem em people words lines items requests "
                                         "records users files rows columns ports years dollars", w);
    };
    const auto is_anchor = [&](size_t i) { return find_word("hours local utc gmt est pst cet", word(i)) || (find_word("your my our", word(i)) && word(i + 1) == "time"); };
    // The words from `i` to `end` can be a time: "in 1430" is a year, and "at 1430 files" is a count.
    const auto fits_time = [&](size_t i, size_t end) {
        const auto not_time = [](std::string_view w) { return find_word("in since year port rfc iso over under", w).has_value(); };
        const auto lead = before(i, 1), earlier = before(i, 2);
        return !not_time(lead) && !not_time(earlier) && !of_amount(earlier) && !counts(word(end)) && (is_lead(lead) || is_anchor(end));
    };
    // One or two digits, but not more than `most`.
    const auto part = [](std::string_view s, unsigned most) { return s.size() <= 2 && parse_number<unsigned>(s).value_or(most + 1) <= most; };

    const auto is_range  = [&](size_t i) {
        if (i + 3 >= words.size() || !part(words[i].text, 23) || !find_word("to until through", words[i + 1].text)) return false;
        const auto & hour = words[i + 2], & minutes = words[i + 3];
        return hour.lead.empty() && part(hour.core, 23) && hour.tail == "," && minutes.lead.empty() && minutes.core.size() == 2 && part(minutes.core, 55) && "05"sv.contains(minutes.core[1]) &&
               (i == 0 || !ends_sentence(words[i - 1].text)) && fits_time(i, i + 4);
    };
    const auto is_digits = [&](size_t i) {
        const auto core = words[i].core;
        const bool year = core.starts_with("19") || core.starts_with("20");
        return core.size() == 4 && part(core.substr(0, 2), 23) && part(core.substr(2), 59) && fits_time(i, i + 1) && (!year || is_anchor(i + 1));
    };
    const auto has_dot   = [&](size_t i) {
        const auto & [_, _, core, tail, _] = words[i];
        const size_t dot = core.find('.');
        if (dot > 2 || core.size() < dot + 3) return false;
        const auto hour = core.substr(0, dot), minutes = core.substr(dot + 1, 2);
        const auto half = lower_ascii(core.substr(dot + 3)), next = tail.empty() ? word(i + 1) : std::string();
        if (!part(hour, 23) || hour == "0" || hour == "00" || !part(minutes, 59) || counts(next)) return false;
        if (!half.empty()) return half == "am" || half == "pm";
        return find_word("am pm a.m p.m o'clock o’clock", next) || (is_lead(before(i, 1)) && !of_amount(before(i, 2)));
    };

    Changes changes;
    for (size_t i = 0; i < words.size(); ++i) {
        const auto core = words[i].core;
        if (core.empty() || !is_digit(core[0])) continue;
        if (is_range(i)) {
            const auto hour = words[i + 2].core, minutes = words[i + 3].core;
            changes.push_back({ core, std::format("{}:00", core) });
            changes.push_back({ from_to(hour, minutes), std::format("{}:{}", hour, minutes) });
            i += 3;
        } else if (is_digits(i)) {
            changes.push_back({ core, std::format("{}:{}", core.substr(0, 2), core.substr(2)) });
        } else if (has_dot(i)) {
            changes.push_back({ core.substr(core.find('.'), 1), ":" });
        }
    }
    return changes;
}

// --- Addresses: "alex.smith at example dot com" ---

bool all_parts(std::string_view s, bool (*fits)(std::string_view)) { return std::ranges::all_of(split(s, '.'), fits); }

Changes find_addresses(std::string_view text) {
    constexpr std::string_view kFileEndings =
        "rs ts tsx js jsx py go sh zsh so md mdx json jsonl ndjson toml yaml yml txt html css scss sql swift kt java rb php cpp hpp c h wgsl onnx gguf plist xcprivacy proto graphql tf nix lua zig "
        "csv xml pdf png jpg jpeg svg gif mp3 mp4 wav zip tar gz dmg pkg app exe dll log env lock bak tmp cfg ini conf com org net io dev ai edu gov xyz gg";
    const auto is_name = [](std::string_view s) { return !s.empty() && is_alpha(s[0]) && std::ranges::all_of(s, [](char c) { return is_alnum(c) || c == '_' || c == '-'; }); };
    const auto is_host = [](std::string_view s) { return !s.empty() && s[0] != '-' && s.back() != '-' && std::ranges::all_of(s, [](char c) { return is_alnum(c) || c == '-'; }); };
    const auto words   = words_of(text);
    Changes    changes;
    for (size_t i = 0; i + 2 < words.size(); ++i) {
        const auto & name = words[i];
        if (!name.core.contains('.') || !name.tail.empty() || !all_parts(name.core, is_name) || !equal_ascii(words[i + 1].text, "at") || !words[i + 1].near) continue;
        const auto parts = split(name.core, '.');
        if (find_word(kFileEndings, lower_ascii(parts.back())) || std::ranges::all_of(parts, [](auto p) { return p.size() < 2; })) continue;

        const auto continues = [&](size_t k) { return k < words.size() && words[k].near && words[k].lead.empty() && all_parts(words[k].core, is_host); };
        if (!continues(i + 2)) continue;
        size_t last   = i + 2;
        auto   domain = lower_ascii(words[last].core);
        while (words[last].tail.empty() && continues(last + 2) && words[last + 1].near && equal_ascii(words[last + 1].text, "dot")) domain += "." + lower_ascii(words[last += 2].core);
        if (!domain.contains('.') || !find_word(kMailEndings, domain.substr(domain.rfind('.') + 1))) continue;
        changes.push_back({ from_to(name.core, words[last].core), lower_ascii(name.core) + "@" + domain });
        i = last;
    }
    return changes;
}

// --- Names: "elena.morals@example.com" in a text with "Elena Morales" ---

// One letter is different, missing, or too much.
bool is_one_edit(std::string_view a, std::string_view b) {
    while (!a.empty() && !b.empty() && a.front() == b.front()) a.remove_prefix(1), b.remove_prefix(1);
    while (!a.empty() && !b.empty() && a.back() == b.back()) a.remove_suffix(1), b.remove_suffix(1);
    return std::max(a.size(), b.size()) == 1;
}

Changes correct_names(std::string_view text) {
    const auto is_word = [](std::string_view s, size_t least) { return s.size() >= least && std::ranges::all_of(s, [](char c) { return is_alpha(c); }); };
    const auto is_name = [&](std::string_view s, size_t least) { return is_word(s, least) && upper_ascii(s[0]) == s[0] && lower_ascii(s.substr(1)) == s.substr(1); };
    const auto words   = words_of(text);
    std::vector<std::pair<std::string, std::string>> names;  // "elena" and "morales".
    for (size_t i = 1; i < words.size(); ++i) {
        auto last = words[i].core;
        for (const auto end : { "'s"sv, "’s"sv })
            if (last.ends_with(end)) last.remove_suffix(end.size());
        if (words[i - 1].tail.empty() && words[i].lead.empty() && is_name(words[i - 1].core, 3) && is_name(last, 4)) names.emplace_back(lower_ascii(words[i - 1].core), lower_ascii(last));
    }
    Changes changes;
    for (const auto & w : words) {
        const size_t dot = w.core.find('.'), at = w.core.find('@');
        if (at == w.core.npos || dot > at) continue;
        const auto first = w.core.substr(0, dot), last = w.core.substr(dot + 1, at - dot - 1);
        if (!is_word(first, 1) || !is_word(last, 4)) continue;
        const std::string * best = nullptr;
        bool                sure = true;
        for (const auto & [a, b] : names) {
            if (!equal_ascii(a, first)) continue;
            if (equal_ascii(b, last)) sure = false;  // The address is correct.
            if (is_one_edit(b, lower_ascii(last))) sure &= !best || *best == b, best = &b;
        }
        if (!best || !sure) continue;
        auto with = *best;
        if (std::ranges::none_of(last, [](char c) { return lower_ascii(c) == c; })) with = upper(with);
        else if (upper_ascii(last[0]) == last[0]) with[0] = upper_ascii(with[0]);
        changes.push_back({ last, std::move(with) });
    }
    return changes;
}

// --- Files and versions: "main dot rs", "types dot d dot ts", and "v twenty four dot zero dot one" ---

bool is_file_name(std::string_view s) {
    constexpr std::string_view kProse =
        "a all also am an and any are as at be been big black blue both but by can connect could did do does each eight even every five for four from get got green had has have he her here him his "
        "how if in into is it its just let little may me might must my nine no nor not of on one only onto or our over polka put red say see set seven she should single six small so some ten than "
        "that the their them then there these they this those three tiny to too two under up us use very was we were what when where white who why will with would yet you your";
    const auto name = s.substr(s.rfind('/') + 1);
    return name.size() >= 2 && name.size() <= 64 && s.rfind('/') != 0 && !s.contains("..") && std::ranges::all_of(s, [](char c) { return is_alnum(c) || "_-./"sv.contains(c); }) &&
           (is_alnum(name.front()) || name.front() == '_') && is_alnum(name.back()) && std::ranges::any_of(name, [](char c) { return is_alpha(c); }) && !find_word(kProse, lower_ascii(name));
}
// "24" or "24.1".
bool is_version(std::string_view s) {
    return std::ranges::count(s, '.') <= 1 && all_parts(s, [](std::string_view p) { return !p.empty() && p.size() <= 4 && std::ranges::all_of(p, [](char c) { return is_digit(c); }); });
}

Changes find_files(std::string_view text) {
    constexpr std::string_view kMiddles = "config d gen generated min module pb spec stories test";
    constexpr std::string_view kEndings = "c cpp css env gguf go graphql h hpp html java js json jsonl jsx kt lock lua md mdx ndjson nix onnx plist proto py rb rs scss sh sql swift tf toml ts tsx "
                                          "wgsl xcprivacy yaml yml zig zsh";
    const auto words = words_of(text);
    const auto word  = [&](size_t i) { return lower_ascii(words[i].core); };
    const auto joins = [&](size_t i) { return i < words.size() && words[i].near && words[i].lead.empty() && words[i - 1].tail.empty(); };
    // The word `i` comes after "dot".
    const auto after_dot = [&](size_t i) { return joins(i) && joins(i - 1) && equal_ascii(words[i - 1].text, "dot"); };
    const auto is_ending = [&](size_t i) { return after_dot(i) && find_word(kEndings, word(i)) && !(after_dot(i + 2) && find_word(kMailEndings, word(i + 2))); };

    // A number that starts at `i`, and the place after it.
    using Part         = std::pair<std::string, size_t>;
    const auto part_at = [&](size_t i) -> std::optional<Part> {
        if (!joins(i)) return {};
        const auto core  = word(i);
        const auto parts = split(core, '-');
        const auto one   = [](std::string_view w) { return small_number(w).value_or(0) % 10 * (small_number(w).value_or(10) < 10); };
        if (is_version(core)) return Part{ core, i + 1 };
        if (const auto n = small_number(core)) return Part{ std::to_string(*n), i + 1 };
        const auto ten = tens(parts[0]);
        if (!ten || parts.size() > 2 || (parts.size() == 2 && !one(parts[1]))) return {};
        if (parts.size() == 2) return Part{ std::to_string(*ten + one(parts[1])), i + 1 };
        const auto next = joins(i + 1) ? one(word(i + 1)) : 0;
        return Part{ std::to_string(*ten + next), i + (next ? 2 : 1) };
    };

    Changes changes;
    for (size_t i = 0; i < words.size(); ++i) {
        const auto core = words[i].core;
        if (core.empty() || !words[i].tail.empty()) continue;
        std::optional<Part> part;
        std::string         version;
        if (equal_ascii(core, "v") || equal_ascii(core, "version")) version = std::string(core) + (core.size() > 1 ? " " : ""), part = part_at(i + 1);
        else if (lower_ascii(core[0]) == 'v' && is_version(core.substr(1))) version = core[0], part = Part{ core.substr(1), i + 1 };
        size_t dots = 0;
        while (part) {
            version += part->first;
            const auto next = dots < 3 && after_dot(part->second + 1) ? part_at(part->second + 1) : std::nullopt;
            if (!next) break;
            version += '.', part = next, ++dots;
        }
        if (dots > 0) {
            changes.push_back({ from_to(core, words[part->second - 1].core), std::move(version) });
            i = part->second - 1;
        } else if (is_file_name(core)) {
            const size_t end = after_dot(i + 2) && find_word(kMiddles, word(i + 2)) && is_ending(i + 4) ? i + 4 : is_ending(i + 2) ? i + 2 : i;
            if (end == i) continue;
            std::string file(core);
            for (size_t k = i + 2; k <= end; k += 2) file += "." + word(k);
            changes.push_back({ from_to(core, words[end].core), std::move(file) });
            i = end;
        }
    }
    return changes;
}

}  // namespace

void finish_text(std::string & text, bool clock_times) {
    if (clock_times && text.find_first_of("0123456789") != text.npos) change(text, find_times(text));
    if (text.contains('.')) change(text, find_addresses(text));
    if (text.contains('@')) change(text, correct_names(text));
    if (find_ascii(text, "dot") != text.npos) change(text, find_files(text));
}

}  // namespace cex::cleanup
