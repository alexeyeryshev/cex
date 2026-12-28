#include "stop_phrase.hpp"
#include "unicode.hpp"

namespace cex {
namespace {

constexpr size_t kNone = std::string_view::npos;

bool joins_words(char32_t c) { return c == '\'' || c == '-' || c == U'’'; }

// The last word: letters and digits, with the apostrophes and hyphens next to them.
std::string_view last_word(std::string_view t) {
    size_t begin = t.size(), end = begin;
    bool   letters = false;
    for (size_t i = begin; i > 0; begin = i) {
        const char32_t c      = previous_char(t, i);
        const bool     letter = is_alnum(c);
        if (!letter && !joins_words(c)) {
            if (letters) break;
            end = i;
        }
        letters |= letter;
    }
    return letters ? t.substr(begin, end - begin) : std::string_view();
}
// Compares the letters and digits, so "don't" and "dont" are equal.
bool same_word(std::string_view a, std::string_view b) {
    const auto next = [](std::string_view s, size_t & i) -> char32_t {
        while (i < s.size())
            if (const char32_t c = next_char(s, i); is_alnum(c)) return fold_case(c);
        return 0;
    };
    for (size_t i = 0, k = 0;;) {
        const char32_t x = next(a, i), y = next(b, k);
        if (x != y) return false;
        if (x == 0) return true;
    }
}

// Where the phrase starts at the end of the text, or none.
size_t find_at_end(std::string_view text, std::string_view phrase) {
    size_t start = kNone;
    for (;;) {
        const auto want = last_word(phrase);
        if (want.empty()) return start;
        const auto word = last_word(text);
        if (word.empty() || !same_word(word, want)) return kNone;
        start  = static_cast<size_t>(word.data() - text.data());
        text   = text.substr(0, start);
        phrase = phrase.substr(0, static_cast<size_t>(want.data() - phrase.data()));
    }
}

}  // namespace

Result<std::string> check_stop_phrase(std::string_view raw) {
    std::string phrase(trim(cut(join(split_words(raw), " "), 120)));
    size_t      words = 0, letters = 0;
    for (std::string_view rest = phrase, word; !(word = last_word(rest)).empty(); rest = rest.substr(0, static_cast<size_t>(word.data() - rest.data()))) ++words;
    for (size_t i = 0; i < phrase.size();) letters += is_letter(next_char(phrase, i));
    if (words < 2) return fail("stop phrase must have at least 2 words");
    if (letters < 6) return fail("stop phrase must have at least 6 letters");
    return phrase;
}

StopPhrase::StopPhrase(std::string_view phrase) : phrase_(check_stop_phrase(phrase).value_or("stop dictation")) {}

bool StopPhrase::hears(std::string_view live_text) {
    const bool before = std::exchange(ends_, find_at_end(live_text, phrase_) != kNone);
    return !heard_ && before && ends_ && (heard_ = true);
}

void StopPhrase::remove_from(std::string & text) const {
    if (const size_t start = find_at_end(text, phrase_); start != kNone)
        text.resize(trim_end(std::string_view(text).substr(0, start), [](char32_t c) { return is_space(c) || std::u32string_view(U",;:–—").contains(c); }).size());
}

}  // namespace cex
