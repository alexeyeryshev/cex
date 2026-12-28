// The words of a text for the clean-up model, and the words that the clean-up must not change.
#pragma once
#include "../text/unicode.hpp"

#include <span>

namespace cex::cleanup {

// A word with the space or the dash after it. The atoms are views into the text, and all of them together are the text.
struct Atom {
    std::string_view core, gap;                        // "report," and " ", or "So" and "—".
    [[nodiscard]] std::string_view for_model() const;  // The core with the dash: "So—".
};
std::vector<Atom> split_atoms(std::string_view text);  // The text must not start with a space.

bool        is_cjk(char32_t c);
std::string bare(std::string_view word);           // "Don’t," is "don't".
bool        ends_sentence(std::string_view word);  // With "." or "?" or "!", also before quotes and brackets.
bool        closes(char32_t c);                    // A quote or a bracket that can follow the end of a sentence.
bool        keeps_marks(std::string_view word);    // "useState", "src/main", "--help", and "v1.2".
bool        keeps_case(std::string_view word);     // Also each word with a digit.

// The position of a word in a list such as "zero one two".
std::optional<size_t> find_word(std::string_view list, std::string_view word);

// What the model wants to do with a word. A correction is "Tuesday, no wait," before "Wednesday".
enum class Edit : uint8_t { keep, opener, filler, restart, correction };
// Takes back the deletions that change the meaning, such as "not", "useState", "She was like, wait", and "Go, go, go!".
void keep_meaning(std::span<const Atom> atoms, std::span<Edit> edits);

}  // namespace cex::cleanup
