// Finds passages in the transcripts.
//
//     MeetingIndex index;
//     for (const Meeting & m : library.list()) index.add(m, library.lines(m));
//     for (const MeetingHit & hit : index.search("release date")) ...
//
// A passage is a turn of at most 60 words, or the title with the summary. The order is BM25. A word matches the same word, the
// same stem, a longer word with this start, and, with `fuzzy`, a word with one other letter.
#pragma once
#include "format.hpp"

#include <unordered_map>

namespace cex {

struct MeetingHit {
    std::string meeting_id, title, speaker;
    int64_t     start_ms = 0, end_ms = 0;
    int64_t     score = 0;  // Times 1000.
    std::string snippet;    // One line.
};

class MeetingIndex {
  public:
    void                                  add(const Meeting & m, std::span<const MeetingLine> lines);
    [[nodiscard]] std::vector<MeetingHit> search(std::string_view query, bool fuzzy = true, size_t limit = 20) const;

  private:
    struct Passage {
        size_t      meeting = 0, words = 0;
        std::string speaker, snippet;
        int64_t     start_ms = 0, end_ms = 0;
    };
    void add(Passage passage, std::string_view text);

    std::vector<std::pair<std::string, std::string>> meetings_;  // The ids and the titles.
    std::vector<Passage>                             passages_;
    std::unordered_map<std::string, uint32_t>        numbers_;  // Each different word has a number.
    std::vector<uint32_t>                            words_;    // The numbers of all words, one passage after the other.
};

}  // namespace cex
