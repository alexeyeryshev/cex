// The history of the dictations in one append-only file.
//
// Each record holds a folded search key: " token token token ", without case and diacritics. A word of a query
// matches the start of a word, so the needle for `cac` is " cac". A search walks the records from the newest to
// the oldest and stops at the limit. A search without a result reads every key, about 2 MB for 10,000 dictations.
//
// An append writes the header after the record, so a crash keeps the old history. Every other change writes a new
// file that replaces the old file. A `History` object is a snapshot: it stays valid during changes.
//
// If the file is damaged or from another version, a change first gives it another name ("history.cexlog.damaged-TIME")
// and starts a new file. So Cex loses no new dictation, and it does not delete the old ones.
#pragma once
#include "../base/files.hpp"
#include "../base/signal.hpp"

#include <span>

namespace cex {

// One dictation. The texts belong to the snapshot, or to the caller that adds the entry.
struct Entry {
    int64_t          id = 0, created_ms = 0;
    uint64_t         audio_bytes = 0;
    uint32_t         audio_ms = 0, asr_ms = 0, cleanup_ms = 0, words = 0;
    std::string_view text, app, raw, model;
    std::string_view audio;  // The name of a file in the `recordings` folder.
    // The result before the user transcribed the recording again.
    std::string_view old_text, old_raw, old_model;
    uint32_t         old_asr_ms = 0;
    std::string_view key;  // The store makes it.

    [[nodiscard]] bool can_undo() const { return !old_text.empty(); }
};

class History {
  public:
    struct Totals {
        uint64_t entries = 0, words = 0, audio_ms = 0, audio_bytes = 0;
        // Compares speech with a keyboard.
        [[nodiscard]] uint64_t words_per_minute() const { return audio_ms ? words * 60'000 / audio_ms : 0; }
        [[nodiscard]] uint64_t seconds_saved(int typing_wpm) const;
        bool                   operator==(const Totals &) const = default;
    };

    static Result<History> open(const std::string & path);
    History() = default;

    [[nodiscard]] Totals totals() const { return totals_; }
    // Calls `visit` for each match, newest first. An empty query matches every entry. `visit` returns false to stop.
    void                                search(std::string_view query, const Fn<bool(const Entry &)> & visit) const;
    [[nodiscard]] std::vector<Entry>    find(std::string_view query, size_t limit) const;
    [[nodiscard]] std::optional<Entry>  get(int64_t id) const;
    // For a list that shows a few rows of many: the place of each match in the file, newest first, and the entry there.
    [[nodiscard]] std::vector<uint64_t> places(std::string_view query) const;
    [[nodiscard]] Entry                 at(uint64_t place) const;

    // Adds entries in order and returns the last id. An entry with id 0 gets the next id, and `accept` can then change the
    // entry. An entry without words gets their count.
    static Result<int64_t> append(const std::string & path, std::span<const Entry> entries, const Fn<void(Entry &)> & accept = {});
    // Adds the dictations of another app at their place in time, but not twice: the same time and the same text is the same
    // dictation. Each new entry gets an id, and `accept` can then change it. Returns the number of new entries.
    static Result<size_t> merge(const std::string & path, std::span<const Entry> entries, const Fn<void(Entry &)> & accept);

    // Reads every entry, oldest first. `change` can edit the entry. It returns false to remove the entry.
    static Result<> rewrite(const std::string & path, const Fn<bool(Entry &)> & change);

  private:
    MappedFile file_;
    size_t     end_ = 0;
    Totals     totals_;
};

// The history of the app, with the recordings.
class HistoryStore : NoCopy {
  public:
    HistoryStore(std::string path, std::string recordings) : path_(std::move(path)), recordings_(std::move(recordings)) {}

    [[nodiscard]] Result<History>     open() const { return History::open(path_); }
    [[nodiscard]] const std::string & path() const { return path_; }
    [[nodiscard]] const std::string & recordings() const { return recordings_; }
    // The path of the recording of an entry, or empty if there is none.
    [[nodiscard]] std::string recording(const Entry & e) const;

    // `accept` gets the entry with its id, for example to name its recording:
    //     store.add(entry, [&](Entry & e) { e.audio = name = recording_name(e.id); });
    Result<int64_t> add(const Entry & e, const Fn<void(Entry &)> & accept = {});
    Result<size_t>  merge(std::span<const Entry> entries, const Fn<void(Entry &)> & accept);
    // Replaces the text after a new transcription, and keeps the old result for `undo`.
    struct Text {
        std::string text, raw, model;
        uint32_t    asr_ms = 0;
    };
    Result<> retranscribed(int64_t id, const Text & t);
    Result<> undo(int64_t id);
    Result<> remove(int64_t id);
    Result<> clear();  // Deletes everything, also the unreadable files and the recordings without an entry.
    Result<> remove_before(int64_t created_ms);
    Result<> forget_recordings(std::span<const std::string> names);  // The files are gone.
    [[nodiscard]] std::vector<FileInfo> unreadable() const;          // Old files of the history that Cex could not read.

    // `add` and `remove_before` run while no window is open. The store keeps their last error until the History page takes
    // it, or until the same work succeeds.
    [[nodiscard]] std::string take_problem() { return std::exchange(problem_, {}); }

    Signal<> changed;  // Also after an error that waits for the page.

  private:
    Result<> rewrite(const Fn<bool(Entry &)> & change);
    void     remove_unreadable(int64_t before_ms) const;
    void     keep_problem(std::string_view what, const Error * error);
    std::string path_, recordings_, problem_;
};

}  // namespace cex
