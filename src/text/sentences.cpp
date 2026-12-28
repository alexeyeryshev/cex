#include "steps.hpp"
#include "unicode.hpp"

#include <algorithm>
#include <array>
#include <cstring>

namespace cex::steps {
namespace {

using namespace std::string_view_literals;

// A period after these words does not end a sentence.
constexpr std::array kAbbreviations{ "e.g."sv, "i.e."sv, "etc."sv, "vs."sv, "mr."sv, "mrs."sv, "ms."sv, "dr."sv, "prof."sv, "jr."sv, "sr."sv, "st."sv, "fig."sv, "no."sv, "al."sv };
// Speech models often write these words two times.
constexpr std::array kDoubled{ "a"sv, "an"sv, "the"sv, "to"sv, "of"sv, "in"sv, "is"sv, "it"sv };

bool ends_sentence(std::string_view word) {
    if (one_of(word, kAbbreviations)) return false;
    while (!word.empty() && "\"')]"sv.contains(word.back())) word.remove_suffix(1);
    if (word.ends_with('?') || word.ends_with('!')) return true;
    // "v1." is a number, and "..." is a pause.
    return word.size() > 1 && word.back() == '.' && word[word.size() - 2] != '.' && !is_digit(word[word.size() - 2]);
}

// The first word has only small letters, so a capital does not damage a name, a path, or a variable.
bool starts_with_prose(std::string_view t) {
    size_t i = 0;
    while (i < t.size() && static_cast<unsigned char>(t[i]) > ' ') {
        const bool last = i + 1 == t.size() || static_cast<unsigned char>(t[i + 1]) <= ' ';
        if ((t[i] >= 'a' && t[i] <= 'z') || (i > 0 && t[i] == '\'')) ++i;
        else if (i > 0 && t.substr(i).starts_with("’")) i += "’"sv.size();
        else if (i > 0 && last && ".,!?:;"sv.contains(t[i])) break;
        else return false;
    }
    return i > 1 || (i == 1 && (t[0] == 'a' || t[0] == 'i'));
}

// No space separates two characters of Chinese and Japanese text.
bool joins_without_space(std::string_view before, std::string_view t) {
    const auto wide = [](char32_t c) { return (c >= 0x3000 && c < 0xA000) || c == U'，' || c == U'！' || c == U'？'; };
    size_t     i    = 0;
    return wide(char_before(before, before.size())) && wide(next_char(t, i));
}

}  // namespace

void trim_ends(std::string & t) {
    const auto middle = trim_spaces(t);
    if (middle.size() == t.size()) return;
    const auto start = static_cast<size_t>(middle.data() - t.data());
    t.resize(start + middle.size());
    t.erase(0, start);
}

void collapse_spaces(std::string & t) {
    size_t n = 0;  // The size of the result, which is never longer than the text before `c`.
    for (const char c : t) {
        const bool space = c == ' ' || c == '\t' || c == '\r';
        if (c == '\n' && n > 0 && t[n - 1] == ' ') --n;
        if ((space || c == '\n') && n == 0) continue;
        if (!space) t[n++] = c;
        else if (t[n - 1] != ' ' && t[n - 1] != '\n') t[n++] = ' ';
    }
    while (n > 0 && (t[n - 1] == ' ' || t[n - 1] == '\n')) --n;
    t.resize(n);
}

void capitalize(std::string & t) {
    if (starts_with_prose(t)) t[0] = upper_ascii(t[0]);
}

void uncapitalize(std::string & t) {
    size_t capitals = 0, i = 0;
    for (; i < t.size() && (is_alpha(t[i]) || (i > 0 && t[i] == '\'')); ++i) capitals += t[i] >= 'A' && t[i] <= 'Z';
    const bool pronoun = t.starts_with('I') && (i == 1 || t[1] == '\'');
    if (capitals == 1 && !pronoun) t[0] = lower_ascii(t[0]);
}

void fix_sentences(std::string & t) {
    std::string_view previous;
    size_t           n     = 0;
    bool             start = false;  // The next word starts a sentence.
    for (size_t i = 0; i < t.size();) {
        const auto rest = std::string_view(t).substr(i);
        const auto word = rest.substr(0, rest.find(' '));
        i += word.size() + 1;
        if (word.empty() || (equal_ascii(word, previous) && one_of(word, kDoubled))) continue;
        const bool capital = start && starts_with_prose(word);
        if (n > 0) t[n++] = ' ';
        const size_t at = n;
        std::memmove(&t[at], word.data(), word.size());
        n += word.size();
        if (capital) t[at] = upper_ascii(t[at]);
        previous = std::string_view(t).substr(at, n - at);
        start    = ends_sentence(previous);
    }
    t.resize(n);
}

void continue_dictation(std::string & t, std::string_view last) {
    if (t.empty() || joins_without_space(last, t)) return;
    auto       body     = trim(last);
    const bool new_line = last.substr(last.find_last_not_of(" \t\n\v\f\r") + 1).find_first_of("\n\r") != last.npos;
    if (body.empty() && !new_line) return;
    const char end   = new_line ? '\n' : body.back();
    const bool space = !"\n-(["sv.contains(end) && !".,!?;:)]"sv.contains(t[0]);
    while (!body.empty() && (is_space(body.back()) || "\"')]"sv.contains(body.back()))) body.remove_suffix(1);
    if (new_line || (!body.empty() && ".!?"sv.contains(body.back()))) t[0] = upper_ascii(t[0]);
    else if (",;:-"sv.contains(end)) uncapitalize(t);
    if (space) t.insert(0, 1, ' ');
}

void continue_at_caret(std::string & t, std::string_view before) {
    if (t.empty() || before.empty()) return;
    const bool spaced = is_space(before.back());
    while (before.ends_with(' ') || before.ends_with('\t')) before.remove_suffix(1);
    if (before.empty() || before.back() == '\n' || before.back() == '\r') return;

    const char32_t end      = char_before(before, before.size());
    const bool     opens    = U"([{\"'/-#@“‘「『〈《"sv.contains(end);
    const bool     sentence = U".!?:。！？"sv.contains(end);
    if (opens && !spaced) return;
    if (!opens && !sentence) uncapitalize(t);
    if (!spaced && !",.!?;:)]}"sv.contains(t[0]) && !joins_without_space(before, t)) t.insert(0, 1, ' ');
}

}  // namespace cex::steps
