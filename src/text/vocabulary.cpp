#include "vocabulary.hpp"
#include "../base/json.hpp"
#include "steps.hpp"
#include "unicode.hpp"

#include <algorithm>
#include <array>
#include <unordered_map>
#include <unordered_set>

namespace cex {
namespace {

using namespace std::string_view_literals;

// --- Terms ---

std::string single_spaced(std::string_view s) { return join(split_words(s), " "); }
std::string short_text(std::string_view s) { return std::string(trim(cut(single_spaced(s), 64))); }

// The rules of the terms, by their folded phrase. The first rule for a phrase wins, as in the text.
std::unordered_map<std::string, std::string_view> rules_by_phrase(std::span<const Term> terms) {
    std::unordered_map<std::string, std::string_view> out;
    for (const auto & rule : steps::rules_of({}, terms)) out.try_emplace(folded(rule.find), rule.with);
    return out;
}

void add_sound(Term & t, std::string_view sound) {
    auto       s    = short_text(sound);
    const auto same = [&](const std::string & other) { return equal_folded(other, s); };
    if (!s.empty() && !same(t.term) && t.sounds_like.size() < kMaxSounds && std::ranges::none_of(t.sounds_like, same)) t.sounds_like.push_back(std::move(s));
}

std::string csv_field(std::string_view s) {
    return s.find_first_of(",\"\r\n") == s.npos ? std::string(s) : std::format("\"{}\"", replace_all(s, "\"", "\"\""));
}
// A field in quotes can contain commas, line breaks, and quotes (RFC 4180).
std::vector<std::vector<std::string>> csv_rows(std::string_view s) {
    std::vector<std::vector<std::string>> rows(1);
    std::string                           field;
    bool                                  quoted = false;
    for (size_t i = 0; i < s.size(); ++i) {
        const char c = s[i];
        if (quoted) {
            if (c != '"') field += c;
            else if (s.substr(i + 1).starts_with('"')) field += s[++i];
            else quoted = false;
        } else if (c == '"' && field.empty()) {
            quoted = true;
        } else if (c == ',' || c == '\n' || c == '\r') {
            rows.back().push_back(std::exchange(field, {}));
            if (c != ',') rows.emplace_back();
        } else {
            field += c;
        }
    }
    rows.back().push_back(std::move(field));
    return rows;
}
bool is_csv_header(const std::vector<std::string> & row) {
    const auto is = [&](size_t i, std::initializer_list<std::string_view> names) {
        return std::ranges::any_of(names, [&](auto name) { return equal_ascii(trim(row[i]), name); });
    };
    return is(0, { "term", "term (required)" }) && (row.size() < 2 || is(1, { "", "sounds_like", "sounds like", "aliases" }));
}

// --- Words on the screen ---

constexpr std::array kCommonWords{
    "the"sv,   "this"sv,   "that"sv,  "with"sv,   "from"sv,   "have"sv,   "will"sv,   "your"sv,  "just"sv,  "into"sv, "when"sv, "then"sv, "what"sv,   "where"sv, "which"sv,    "about"sv,
    "there"sv, "their"sv,  "these"sv, "those"sv,  "would"sv,  "could"sv,  "should"sv, "after"sv, "before"sv, "right"sv, "still"sv, "think"sv, "really"sv, "please"sv, "thanks"sv, "hello"sv,
    "make"sv,  "also"sv,   "some"sv,  "more"sv,   "only"sv,   "very"sv,   "good"sv,   "well"sv,  "here"sv,  "file"sv, "code"sv, "text"sv, "line"sv,   "open"sv,  "close"sv,    "save"sv,
    "edit"sv,  "view"sv,   "window"sv, "help"sv,  "settings"sv, "general"sv, "history"sv, "untitled"sv, "document"sv, "search"sv, "default"sv,
};

bool is_small(char c) { return c >= 'a' && c <= 'z'; }
bool is_capital(char c) { return c >= 'A' && c <= 'Z'; }

// "DotScope", "hex_dsp", "f32x4", and "Parakeet".
bool is_name(std::string_view word) {
    if (word.size() < 4 || word.size() > 48) return false;
    const bool small = std::ranges::any_of(word, is_small), capital = std::ranges::any_of(word, is_capital);
    if (!small && !capital) return false;
    if (std::ranges::any_of(word, [](char c) { return is_digit(c) || c == '_' || c == '-'; })) return true;
    for (size_t i = 1; i < word.size(); ++i)
        if (is_capital(word[i]) && is_small(word[i - 1])) return true;
    return is_capital(word[0]) && small && !one_of(word, kCommonWords);
}
// The number of changed letters without case, or `limit` + 1 if there are more. Only for short words.
size_t distance(std::string_view a, std::string_view b, size_t limit) {
    std::array<size_t, 65> row;
    if (std::max(a.size(), b.size()) - std::min(a.size(), b.size()) > limit || b.size() >= row.size()) return limit + 1;
    for (size_t k = 0; k <= b.size(); ++k) row[k] = k;
    for (size_t i = 1; i <= a.size(); ++i) {
        size_t diagonal = std::exchange(row[0], i), least = i;
        for (size_t k = 1; k <= b.size(); ++k) {
            const size_t change = diagonal + (lower_ascii(a[i - 1]) != lower_ascii(b[k - 1]));
            diagonal = std::exchange(row[k], std::min({ row[k] + 1, row[k - 1] + 1, change }));
            least    = std::min(least, row[k]);
        }
        if (least > limit) return limit + 1;
    }
    return std::min(row[b.size()], limit + 1);
}

// A word of a text, and the marks around it.
struct Token {
    std::string_view before, word, after;
};
Token token(std::string_view s, std::string_view marks = ".,?!:;\"()[]") {
    const size_t begin = std::min(s.find_first_not_of(marks), s.size()), end = std::max(s.find_last_not_of(marks) + 1, begin);
    return { s.substr(0, begin), s.substr(begin, end - begin), s.substr(end) };
}
struct ScreenName {
    std::string_view              text;
    std::vector<std::string_view> parts;
};

// The words at the start of `tokens` say this name in parts: "dot scope".
bool says(std::span<const Token> tokens, const ScreenName & name) {
    const size_t n = name.parts.size();
    if (n < 2 || n > tokens.size()) return false;
    for (size_t i = 0; i < n; ++i)
        if (!equal_ascii(tokens[i].word, name.parts[i]) || (i > 0 && !tokens[i].before.empty()) || (i + 1 < n && !tokens[i].after.empty())) return false;
    return true;
}
const ScreenName * find_parts(std::span<const Token> tokens, std::span<const ScreenName> names) {
    // The name with the most words wins, then a name that starts with a capital.
    const auto         rank = [](const ScreenName & n) { return std::pair(n.parts.size(), is_capital(n.text[0])); };
    const ScreenName * best = nullptr;
    for (const auto & name : names)
        if (says(tokens, name) && (!best || rank(name) > rank(*best))) best = &name;
    return best;
}
const ScreenName * find_similar(std::string_view word, std::span<const ScreenName> names) {
    if (word.size() < 4 || one_of(word, kCommonWords)) return nullptr;
    for (const auto & name : names)
        if (equal_ascii(word, name.text)) return &name;
    const ScreenName * best  = nullptr;
    size_t             least = 3;
    for (const auto & name : names) {
        const auto n = name.text;
        if (n.size() < 5 || word.size() < 5 || lower_ascii(n[0]) != lower_ascii(word[0])) continue;
        const size_t limit = n.size() >= 8 ? 2 : 1, d = distance(word, n, limit);
        if (d <= limit && d < least) least = d, best = &name;
    }
    return best;
}

}  // namespace

std::vector<std::string_view> spoken_parts(std::string_view name) {
    std::vector<std::string_view> parts;
    size_t                        start = 0;
    const auto                    add   = [&](size_t end, size_t next) {
        if (end > start) parts.push_back(name.substr(start, end - start));
        start = next;
    };
    for (size_t i = 0; i < name.size(); ++i) {
        if (name[i] == '_' || name[i] == '-') add(i, i + 1);
        else if (i > start && is_capital(name[i]) && is_alnum(name[i - 1]) && (!is_capital(name[i - 1]) || (i + 1 < name.size() && is_small(name[i + 1])))) add(i, i);
    }
    add(name.size(), name.size());
    return parts;
}

Term make_term(std::string_view term, std::string_view sounds_like, char separator) {
    Term t{ short_text(term), {} };
    for (const auto sound : split(sounds_like, separator)) add_sound(t, sound);
    return t;
}
std::string sounds_text(const Term & term) { return join(term.sounds_like, ", "); }

void merge_terms(std::vector<Term> & terms, std::span<const Term> more) {
    for (const auto & m : more) {
        Term t  = make_term(m.term);
        auto at = std::ranges::find_if(terms, [&](const Term & old) { return equal_folded(old.term, t.term); });
        if (t.term.empty() || (at == terms.end() && terms.size() >= kMaxTerms)) continue;
        if (at == terms.end()) at = terms.insert(at, std::move(t));
        for (const auto & sound : m.sounds_like) add_sound(*at, sound);
    }
}
bool has_phrase(std::span<const Term> terms, std::string_view phrase) {
    const auto same = [&](const std::string & words) { return equal_folded(words, phrase); };
    return std::ranges::any_of(terms, [&](const Term & t) { return same(t.term) || std::ranges::any_of(t.sounds_like, same); });
}
void remove_doubles(std::vector<Replacement> & rules, std::span<const Term> terms) {
    const auto known = rules_by_phrase(terms);
    std::erase_if(rules, [&](const Replacement & r) {
        const auto at = known.find(folded(r.find));
        return r.whole_word && at != known.end() && at->second == r.with;
    });
}
size_t count_term_rules(std::span<const Term> terms, std::span<const Replacement> rules) {
    auto more = rules_by_phrase(terms);
    for (const auto & r : rules) more.erase(folded(r.find));
    return more.size();
}

std::string print_csv(std::span<const Term> terms) {
    std::string out = "term,sounds_like\n";
    for (const auto & t : terms) out += std::format("{},{}\n", csv_field(t.term), csv_field(join(t.sounds_like, "|")));
    return out;
}
std::vector<Term> parse_csv(std::string_view text) {
    if (text.starts_with("\uFEFF")) text.remove_prefix("\uFEFF"sv.size());
    std::vector<Term> terms;
    bool              first = true;
    for (const auto & row : csv_rows(text)) {
        if (std::ranges::all_of(row, [](const auto & field) { return trim(field).empty(); })) continue;
        if (std::exchange(first, false) && is_csv_header(row)) continue;
        auto t = make_term(row[0], row.size() > 1 ? row[1] : "", '|');
        if (!t.term.empty() && terms.size() < kMaxTerms) terms.push_back(std::move(t));
    }
    return terms;
}

std::string print_hexwords(std::span<const Term> terms) {
    json::Writer w;
    w.open()("version", 1).open("terms", '[');
    for (const auto & t : terms) {
        w.open()("term", t.term).open("soundsLike", '[');
        for (const auto & sound : t.sounds_like) w.item(sound);
        w.close().close();
    }
    return w.close().close().text();
}
Result<std::vector<Term>> parse_hexwords(std::string_view text) {
    const auto         root = json::parse(text);
    const auto *       list = root ? root->find("terms") : nullptr;
    std::vector<Term>  terms;
    bool               good = list && list->array() && root->num("version") == 1;
    if (good) {
        for (const auto & item : *list->array()) {
            const auto * term   = item.find("term");
            const auto & sounds = item.list(item.find("soundsLike") ? "soundsLike" : "sounds_like");
            if (!term || !term->string() || !std::ranges::all_of(sounds, &json::Value::string)) {
                good = false;
                break;
            }
            Term t{ *term->string(), {} };
            for (const auto & sound : sounds) t.sounds_like.push_back(*sound.string());
            merge_terms(terms, std::span(&t, 1));
        }
    }
    if (!good) return fail("invalid or unsupported .hexwords v1 JSON");
    return terms;
}

std::vector<std::string> screen_words(std::string_view window) {
    std::vector<std::string> out;
    const auto               in_name = [](char c) { return is_alnum(c) || c == '_' || c == '-'; };
    for (size_t i = 0; i < window.size() && out.size() < 48;) {
        const size_t start = i;
        while (i < window.size() && in_name(window[i])) ++i;
        const auto word = token(window.substr(start, i - start), "_-").word;
        if (is_name(word) && !std::ranges::contains(out, word)) out.emplace_back(word);
        i += i == start;
    }
    return out;
}

void write_screen_words(std::string & t, std::span<const std::string> words) {
    if (t.empty() || words.empty()) return;
    std::vector<ScreenName> names;
    std::vector<Token>      tokens;
    for (const auto & w : words)
        if (!w.empty()) names.push_back({ w, spoken_parts(w) });
    for (const auto word : split(t, ' '))
        if (!word.empty()) tokens.push_back(token(word));

    std::string out(t.starts_with(' ') ? " " : "");
    for (size_t i = 0; i < tokens.size();) {
        const auto   rest   = std::span(tokens).subspan(i);
        const auto * spoken = find_parts(rest, names);
        const auto * name   = spoken ? spoken : find_similar(rest[0].word, names);
        const size_t used   = spoken ? spoken->parts.size() : 1;
        if (i > 0) out += ' ';
        ((out += rest[0].before) += name ? name->text : rest[0].word) += rest[used - 1].after;
        i += used;
    }
    t.swap(out);
}

std::vector<SpeechTerm> speech_vocabulary(const Settings & s, std::span<const std::string> screen_words) {
    std::vector<SpeechTerm>                 out;
    std::unordered_map<std::string, size_t> index;   // By the folded term.
    std::unordered_set<std::string>         sounds;  // The first rule for a sound wins, as in the text.
    // The entry of a term, or null if the list is full.
    const auto entry = [&](const std::string & term, size_t max) -> SpeechTerm * {
        const auto [at, added] = index.try_emplace(folded(term), out.size());
        if (added && out.size() >= max) return index.erase(at), nullptr;
        return added ? &out.emplace_back(SpeechTerm{ term, {} }) : &out[at->second];
    };
    for (const auto & rule : steps::rules_of(s.replacements, s.vocabulary)) {
        const auto term = single_spaced(rule.with), sound = single_spaced(rule.find);
        if (!sounds.insert(folded(sound)).second || term.size() < 2 || term.size() > 64) continue;
        auto * e = entry(term, 256);
        if (e && sound.size() >= 2 && e->sounds_like.size() < 8 && !equal_folded(sound, e->text)) e->sounds_like.push_back(sound);
    }
    if (!s.screen_vocab_enabled) return out;
    for (const auto & word : screen_words) {
        const size_t known = out.size();
        auto *       e     = entry(word, 320);
        if (!e) continue;
        e->from_screen = true;
        if (const auto parts = spoken_parts(word); out.size() > known && parts.size() > 1) e->sounds_like.push_back(lower_ascii(join(parts, " ")));
    }
    return out;
}

std::optional<Correction> find_correction(std::string_view pasted, std::string_view now, const Settings & s) {
    const auto words_of = [](std::string_view text) {
        std::vector<std::string_view> out;
        for (const auto part : split_words(text))
            if (const auto word = token(part, ".,?!:;\"'()").word; !word.empty()) out.push_back(word);
        return out;
    };
    const auto a = words_of(pasted), b = words_of(now);
    // One equal word is not enough to find two words in a longer text.
    if (trim(pasted).size() > 240 || a.size() < 2 || b.size() < 2 || (a.size() == 2 && b.size() != 2)) return {};

    // The place in `now` that has the most words of the dictation at its start and at its end.
    size_t prefix = 0, suffix = 0, begin = 0, end = 0;
    for (size_t at = 0; at < b.size(); ++at) {
        size_t p = 0;
        while (p < a.size() && at + p < b.size() && a[p] == b[at + p]) ++p;
        if (p == a.size()) return {};  // The user changed nothing.
        for (size_t n = std::max<size_t>({ a.size() - 2, p, 1 }); n <= a.size() + 2 && at + n <= b.size(); ++n) {
            size_t q = 0;
            while (p + q < std::min(a.size(), n) && a[a.size() - 1 - q] == b[at + n - 1 - q]) ++q;
            const size_t same = p + q, before = a.size() - same, after = n - same;
            if (same <= prefix + suffix || same < (a.size() > 2 ? 2 : 1) || before < 1 || before > 2 || after < 1 || after > 2) continue;
            prefix = p, suffix = q, begin = at, end = at + n;
        }
    }
    if (prefix + suffix == 0) return {};

    const Correction c{ join(std::span(a).subspan(prefix, a.size() - suffix - prefix), " "), join(std::span(b).subspan(begin + prefix, end - suffix - begin - prefix), " ") };
    const auto [least, most] = std::minmax({ c.wrong.size(), c.right.size() });
    const auto knows         = [&](const steps::Rule & rule) { return equal_folded(rule.find, c.wrong); };
    // Two words that have not much in common are a change of the meaning, not a correction.
    if (least < 2 || most > 40 || c.wrong == c.right || distance(c.wrong, c.right, most / 2 + 1) > most / 2 + 1) return {};
    if (std::ranges::any_of(steps::rules_of(s.replacements, s.vocabulary), knows)) return {};
    return c;
}

}  // namespace cex
