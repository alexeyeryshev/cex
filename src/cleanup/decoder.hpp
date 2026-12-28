// Turns the scores of the clean-up model into the clean text: deletes words, writes numbers with digits, and corrects the
// marks and the case. A change needs a high probability.
#pragma once
#include "../base/core.hpp"
#include "../models/models.hpp"
#include "words.hpp"

#include <array>

namespace cex::cleanup {

constexpr size_t kEditLabels = 15, kSpokenLabels = 11, kMarks = 9, kCases = 4, kSide = 64;

// What the model says about one word.
struct Scores {
    std::array<float, kEditLabels>   edit;         // The labels of a deletion.
    std::array<float, kSide>         left, right;  // The mark between two words depends on `left` of the first one and `right` of the second one.
    std::array<float, kCases>        letter_case;
    std::array<float, kSpokenLabels> spoken;  // The labels of numbers and addresses.
};

// The labels of a text are a chain: each label allows only some labels after it.
template <size_t N> using Row = std::array<double, N>;
template <size_t N> struct Chain {
    Row<N>                start, end;
    std::array<Row<N>, N> next;  // next[from][to]
};

class Decoder {
  public:
    static Result<Decoder> parse(std::string_view json);  // The file `runtime.json` of the model.

    [[nodiscard]] std::string decode(std::span<const Atom> atoms, std::span<const Scores> scores, ModelFamily family) const;

    size_t max_tokens = 0;
    bool   has_prefix = false;  // The model reads "<asr:…>" and "<style:…>" before the text.

    struct Limits {
        double keep_bias = 0.2;  // Makes the start of a deletion less likely.
        double least_deletion = 0.5, least_mark = 0.95, least_mark_inside = 0.85, least_case = 0.95;  // Probabilities.
        bool   delete_openers = false, write_numbers = true;
    };

  private:
    [[nodiscard]] std::vector<Edit> find_edits(std::span<const Scores> scores, const Limits & limits) const;
    // The new mark after the word `i`. `next` is the next word that stays.
    [[nodiscard]] size_t find_mark(std::span<const Atom> atoms, std::span<const Scores> scores, size_t i, size_t next, bool qwen) const;

    Chain<kEditLabels>                                    chain_;
    std::array<std::array<float, kMarks>, 2 * kSide + 3> mark_weights_;  // For `left`, `right`, and three facts about the place.
    std::array<float, kMarks>                             mark_bias_;
    Limits                                                qwen_, others_;
};

}  // namespace cex::cleanup
