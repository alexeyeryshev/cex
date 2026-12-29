// The words that the speech model does not know well: the terms of the user, and the names on the screen.
#pragma once
#include "../asr/engine.hpp"
#include "../store/settings.hpp"

namespace cex {

// --- Terms of the user ---

inline constexpr size_t kMaxTerms = 500, kMaxSounds = 16;

// `sounds_like` is a list with commas: "open code, opencode". Removes doubles and cuts long words. The term is empty if
// the text is blank.
Term        make_term(std::string_view term, std::string_view sounds_like = {}, char separator = ',');
std::string sounds_text(const Term & term);  // "open code, opencode"
// How people say a name: "Dot" and "Scope" for "DotScope", "hex" and "dsp" for "hex_dsp".
std::vector<std::string_view> spoken_parts(std::string_view name);
// Adds terms, or more sounds to the terms that are in the list.
void merge_terms(std::vector<Term> & terms, std::span<const Term> more);
// A term writes this phrase already: it is the term, or one of its sounds.
bool has_phrase(std::span<const Term> terms, std::string_view phrase);
// Removes the rules of the user that do the same as a term. Call it after a change of the terms.
void remove_doubles(std::vector<Replacement> & rules, std::span<const Term> terms);
// How many rules the terms add to those of the user.
size_t count_term_rules(std::span<const Term> terms, std::span<const Replacement> rules);

// `term,sounds_like` with `|` between the sounds, and the `.hexwords` file of Hex.
std::string               print_csv(std::span<const Term> terms);
std::vector<Term>         parse_csv(std::string_view text);
std::string               print_hexwords(std::span<const Term> terms);
Result<std::vector<Term>> parse_hexwords(std::string_view text);

// --- Words on the screen ---

// The names in the text of a window: "DotScope", "hex_dsp", and "Parakeet", but not "The".
std::vector<std::string> screen_words(std::string_view window);
// Writes "dot scope" as "DotScope", and "Parakit" as "Parakeet".
void write_screen_words(std::string & text, std::span<const std::string> words);

// What the speech model prefers: the results of the replacements, the terms, and the words on the screen.
std::vector<SpeechTerm> speech_vocabulary(const Settings & s, std::span<const std::string> screen_words = {});

// --- Corrections ---

// The user pasted a dictation, and then changed one or two words of it. `now` is the text of the window some seconds
// later. Empty if the user changed more, changed the meaning, or has a rule for these words.
struct Correction {
    std::string wrong, right;
    bool        operator==(const Correction &) const = default;
};
std::optional<Correction> find_correction(std::string_view pasted, std::string_view now, const Settings & s);

}  // namespace cex
