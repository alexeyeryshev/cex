// Dictation history in one append-only file.
//
// Each record holds a folded search key: " token token token ", with case and diacritics removed. A query
// token matches the start of a word, so the needle for `cac` is " cac". Search walks the records from the
// newest to the oldest and stops at the limit. A miss reads every key, about 2 MB for 10,000 dictations.
//
// The header is written after the record, so a crash during an append leaves the old history intact.
#pragma once
#include <cstdint>
#include <expected>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace cex {

struct Entry {
    int64_t     id = 0, created_ms = 0;
    uint32_t    audio_ms = 0, asr_ms = 0, words = 0;
    std::string raw, text, app, model;
};

struct EntryView {
    int64_t          id = 0, created_ms = 0;
    uint32_t         audio_ms = 0, asr_ms = 0, words = 0;
    std::string_view key, text, app, raw, model;
};

// Splits into words, removes case and diacritics, and joins the words: " like this ".
std::string fold(std::string_view text);

uint32_t count_words(std::string_view text);  // Words separated by ASCII white space.

class History {
  public:
    using Error = std::string;
    struct Totals { uint64_t entries = 0, words = 0; };

    static std::expected<History, Error> open(const std::string & path);
    ~History();
    History(History && o) noexcept;
    History & operator=(History &&) = delete;

    [[nodiscard]] Totals totals() const { return totals_; }

    // Calls `visit` for each match, newest first. An empty query matches every entry.
    void search(std::string_view query, size_t limit, const std::function<void(const EntryView &)> & visit) const;

    // Appends entries in order. An entry with id 0 gets the next id.
    static std::expected<void, Error> append(const std::string & path, const std::vector<Entry> & entries);

  private:
    History() = default;
    const uint8_t * map_ = nullptr;
    size_t          size_ = 0, end_ = 0;
    Totals          totals_;
};

}  // namespace cex
