// The tokens of the clean-up model: byte pairs, the same as in GPT-2. `tokenizer.json` has 3.5 MB of text, so the first
// start writes a compact copy of 0.4 MB, and the next starts only map this copy into memory.
#pragma once
#include "../base/files.hpp"
#include "words.hpp"

namespace cex::cleanup {

// Two tokens that become one token. The pair with the lowest rank is first.
struct Merge {
    uint32_t pair;  // left << 16 | right
    uint16_t rank, token;
};

// The model reads a limited number of tokens, so a long text has more than one window. At the edge of a window, the model does
// not see the words around a word. So the next window starts 16 words earlier, and each window has the answer for one half of
// the words that both have.
struct Window {
    size_t                first_word = 0, skip = 0;  // The window before has the answer for the first `skip` words.
    std::vector<int32_t>  tokens;                    // [CLS], the prefix, the words, and [SEP].
    std::vector<uint16_t> starts;                    // The first token of each word.
};

class Tokenizer {
  public:
    // `copy` is the path of the compact copy.
    static Result<Tokenizer> open(const std::string & json, const std::string & copy);

    std::vector<Window> windows(std::span<const Atom> atoms, std::span<const int32_t> prefix, size_t max_tokens) const;
    // Adds the tokens of one word to `out`.
    void encode(std::string_view word, std::vector<int32_t> & out) const;
    // The number of a token with a fixed text, such as "<asr:parakeet>".
    [[nodiscard]] std::optional<int32_t> find(std::string_view special) const;

  private:
    explicit Tokenizer(MappedFile file);
    void encode_text(std::string_view text, std::vector<int32_t> & out) const;
    void encode_piece(std::string_view piece, std::vector<int32_t> & out) const;

    MappedFile                                         file_;
    std::span<const uint16_t>                          bytes_;   // The token of each byte.
    std::span<const Merge>                             merges_;  // Sorted by pair.
    std::vector<std::pair<std::string_view, uint16_t>> specials_;
    uint16_t                                           start_ = 0, end_ = 0;  // [CLS] and [SEP].
};

}  // namespace cex::cleanup
