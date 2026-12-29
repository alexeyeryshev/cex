#include "history.hpp"

#include "../base/clock.hpp"
#include "../base/log.hpp"
#include "../base/text.hpp"

#include <algorithm>
#include <arm_neon.h>
#include <bit>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <functional>
#include <ranges>
#include <set>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

namespace cex {
namespace {

struct Header {
    char            magic[8] = { 'C', 'E', 'X', 'L', 'O', 'G', '2', '\n' };
    uint64_t        end      = sizeof(Header);
    int64_t         next_id  = 1;
    History::Totals totals;
    uint64_t        reserved = 0;
};
static_assert(sizeof(Header) == 64);

// The texts of an entry, in file order. The search reads only the first text.
constexpr std::string_view Entry::* kTexts[] = { &Entry::key, &Entry::text, &Entry::app, &Entry::raw, &Entry::model, &Entry::audio, &Entry::old_text, &Entry::old_raw, &Entry::old_model };

// The texts, padding to 8 bytes, and a copy of `size` for the backward walk follow the record.
struct Record {
    uint64_t size;
    int64_t  id, created_ms;
    uint64_t audio_bytes;
    uint32_t audio_ms, asr_ms, cleanup_ms, words, old_asr_ms;
    uint32_t bytes[std::size(kTexts)];
};
static_assert(sizeof(Record) == 88);

// Reads the record at `p`. `size` is the size from the end of the record, or 0 for a forward walk.
std::optional<Entry> read_record(const uint8_t * p, size_t room, uint64_t size) {
    Record r;
    if (room < sizeof r + 8) return {};
    std::memcpy(&r, p, sizeof r);
    uint64_t body = 0;
    for (const uint32_t n : r.bytes) body += n;
    if (r.size > room || (size && r.size != size) || r.size < sizeof r + 8 || body > r.size - sizeof r - 8) return {};
    Entry        e{ .id = r.id, .created_ms = r.created_ms, .audio_bytes = r.audio_bytes, .audio_ms = r.audio_ms, .asr_ms = r.asr_ms, .cleanup_ms = r.cleanup_ms, .words = r.words, .old_asr_ms = r.old_asr_ms };
    const char * s = reinterpret_cast<const char *>(p) + sizeof r;
    for (const auto [member, n] : std::views::zip(kTexts, r.bytes)) {
        e.*member = { s, n };
        s += n;
    }
    return e;
}
uint64_t record_size(const uint8_t * p) {
    uint64_t size;
    std::memcpy(&size, p, 8);
    return size;
}

// An entry with a key keeps it.
void add_record(std::string & out, Header & head, Entry e) {
    std::string key;
    // The two spaces between the text key and the app key prevent a match across both.
    if (e.key.empty()) e.key = key = fold(e.text) + fold(e.app);
    e.id    = e.id ? e.id : head.next_id;
    e.words = e.words ? e.words : count_words(e.text);
    Record r{ .size = 0, .id = e.id, .created_ms = e.created_ms, .audio_bytes = e.audio_bytes, .audio_ms = e.audio_ms, .asr_ms = e.asr_ms, .cleanup_ms = e.cleanup_ms, .words = e.words, .old_asr_ms = e.old_asr_ms, .bytes = {} };
    size_t body = 0;
    for (const auto [member, n] : std::views::zip(kTexts, r.bytes)) body += n = static_cast<uint32_t>((e.*member).size());
    r.size          = sizeof r + (body + 7) / 8 * 8 + 8;
    const size_t at = out.size();
    out.append(reinterpret_cast<const char *>(&r), sizeof r);
    for (const auto member : kTexts) out += e.*member;
    out.resize(at + r.size - 8);
    out.append(reinterpret_cast<const char *>(&r.size), 8);

    head.end += r.size;
    head.next_id = std::max(head.next_id, e.id + 1);
    head.totals.entries += 1;
    head.totals.words += e.words;
    head.totals.audio_ms += e.audio_ms;
    head.totals.audio_bytes += e.audio_bytes;
}

bool good_header(const Header & h, uint64_t file_size) { return !std::memcmp(h.magic, Header{}.magic, 8) && h.end >= sizeof(Header) && h.end <= file_size; }
std::unexpected<Error> damaged(const std::string & path) { return fail("{} is not a Cex history file, or it is damaged", path); }

// Opens the file for changes. A `rewrite` can replace the file while this waits for the lock, so it compares the file with the path.
Result<Fd> open_and_lock(const std::string & path) {
    for (;;) {
        Fd          file(::open(path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600));
        struct stat mine{}, now{};
        if (!file || ::flock(file.fd, LOCK_EX) != 0 || ::fstat(file.fd, &mine) != 0) return os_error("open", path);
        if (::lstat(path.c_str(), &now) == 0 && now.st_ino == mine.st_ino) return file;
    }
}
constexpr std::string_view kUnreadable = ".damaged-";

// The file, ready for a change. An empty file gets a header, and a file that is not readable gets another name.
struct OpenFile {
    Fd     file;
    Header head;
};
Result<OpenFile> open_for_change(const std::string & path) {
    for (;;) {
        auto file = open_and_lock(path);
        if (!file) return std::unexpected(file.error());
        struct stat st{};
        Header      head;
        if (::fstat(file->fd, &st) != 0) return os_error("read", path);
        if (st.st_size == 0) {
            if (auto w = write_all(file->fd, &head, sizeof head, 0); !w) return std::unexpected(w.error());
            return OpenFile{ std::move(*file), head };
        }
        const ssize_t n = ::pread(file->fd, &head, sizeof head, 0);
        if (n < 0) return os_error("read", path);
        if (n == sizeof head && good_header(head, static_cast<uint64_t>(st.st_size))) return OpenFile{ std::move(*file), head };
        const std::string other = std::format("{}{}{}", path, kUnreadable, now_ms());
        if (::rename(path.c_str(), other.c_str()) != 0) return os_error("rename", path);
        log("the history is not readable; the file is now {}", file_name(other));
    }
}

// All readable entries, oldest first. If a part in the middle is damaged, the walk from the end finds the entries after it.
std::vector<Entry> all_entries(std::span<const uint8_t> file, size_t end) {
    const uint8_t *    data = file.data();
    std::vector<Entry> out, tail;
    size_t             at = sizeof(Header);
    while (at < end) {
        const auto e = read_record(data + at, end - at, 0);
        if (!e) break;
        out.push_back(*e);
        at += record_size(data + at);
    }
    while (end > at) {
        const uint64_t size = record_size(data + end - 8);
        const auto     e    = size <= end - at ? read_record(data + end - size, size, size) : std::nullopt;
        if (!e) break;
        tail.push_back(*e);
        end -= size;
    }
    out.append_range(tail | std::views::reverse);
    return out;
}

// True if `needle` (which starts with a space) is in `hay`.
bool contains(std::string_view hay, std::string_view needle) {
    if (needle.size() < 2 || hay.size() < needle.size()) return false;
    const char *     p    = hay.data();
    const size_t     last = hay.size() - needle.size();
    const uint8x16_t c0 = vdupq_n_u8(static_cast<uint8_t>(needle[0])), c1 = vdupq_n_u8(static_cast<uint8_t>(needle[1]));
    const uint8x16_t cn = vdupq_n_u8(static_cast<uint8_t>(needle.back()));
    size_t           i  = 0;
    for (; i + 16 + needle.size() <= hay.size() + 1; i += 16) {
        const auto       at  = [&](size_t k) { return vld1q_u8(reinterpret_cast<const uint8_t *>(p + i + k)); };
        const uint8x16_t hit = vandq_u8(vandq_u8(vceqq_u8(at(0), c0), vceqq_u8(at(1), c1)), vceqq_u8(at(needle.size() - 1), cn));
        uint64_t         bits = vget_lane_u64(vreinterpret_u64_u8(vshrn_n_u16(vreinterpretq_u16_u8(hit), 4)), 0);
        for (; bits; bits &= ~(uint64_t{ 0xF } << (std::countr_zero(bits) & ~3)))
            if (!std::memcmp(p + i + (std::countr_zero(bits) >> 2), needle.data(), needle.size())) return true;
    }
    for (; i <= last; ++i)
        if (!std::memcmp(p + i, needle.data(), needle.size())) return true;
    return false;
}

// ASCII punctuation separates the words of a query, and all words must match. A word that has only symbols does not count.
std::vector<std::string> needles(std::string_view query) {
    std::vector<std::string> out;
    bool                     symbols = false;
    for (size_t i = 0; i < query.size();) {
        const auto word = [&](size_t k) { return is_alnum(query[k]) || query[k] == '_' || static_cast<unsigned char>(query[k]) >= 0x80; };
        if (!word(i)) {
            ++i;
            continue;
        }
        size_t end = i;
        while (end < query.size() && word(end)) ++end;
        std::string f = fold(query.substr(i, end - i));
        if (!f.empty()) {
            f.pop_back();  // Without the last space, the final word matches as a prefix.
            out.push_back(std::move(f));
        } else {
            symbols = true;
        }
        i = end;
    }
    if (out.empty() && symbols) out.emplace_back();  // This matches nothing.
    std::ranges::sort(out, std::greater{}, &std::string::size);  // The longest word rejects fastest.
    return out;
}

}  // namespace

uint64_t History::Totals::seconds_saved(int typing_wpm) const {
    const uint64_t typing = words * 60 / static_cast<uint64_t>(typing_wpm < 10 ? 45 : typing_wpm), speaking = audio_ms / 1000;
    return typing > speaking ? typing - speaking : 0;
}

Result<History> History::open(const std::string & path) {
    History  h;
    const Fd file(::open(path.c_str(), O_RDONLY | O_CLOEXEC));
    if (!file) {
        if (errno == ENOENT) return h;  // No dictations yet.
        return os_error("open", path);
    }
    if (::flock(file.fd, LOCK_SH) != 0) return os_error("read", path);
    auto map = MappedFile::from(file);
    if (!map) return std::unexpected(map.error());
    const auto bytes = map->bytes();
    if (bytes.empty()) return h;  // A crash stopped the first append before the header.
    Header head;
    if (bytes.size() < sizeof head) return damaged(path);
    std::memcpy(&head, bytes.data(), sizeof head);
    if (!good_header(head, bytes.size())) return damaged(path);
    h.file_   = std::move(*map);
    h.end_    = head.end;
    h.totals_ = head.totals;
    return h;
}

void History::search(std::string_view query, const Fn<bool(const Entry &)> & visit) const {
    const auto      want = needles(query);
    const uint8_t * data = file_.bytes().data();
    for (size_t at = end_; at > sizeof(Header);) {
        const uint64_t size = record_size(data + at - 8);
        if (size > at - sizeof(Header)) return;  // Damaged: stop at the last good record.
        at -= size;
        const auto e = read_record(data + at, size, size);
        if (!e) return;
        if (std::ranges::all_of(want, [&](const std::string & n) { return contains(e->key, n); }) && !visit(*e)) return;
    }
}
std::vector<Entry> History::find(std::string_view query, size_t limit) const {
    std::vector<Entry> out;
    if (limit) search(query, [&](const Entry & e) { return out.push_back(e), out.size() < limit; });
    return out;
}
std::optional<Entry> History::get(int64_t id) const {
    std::optional<Entry> out;
    search({}, [&](const Entry & e) { return e.id == id ? out = e, false : true; });
    return out;
}

std::vector<uint64_t> History::places(std::string_view query) const {
    std::vector<uint64_t> out;
    if (trim(query).empty()) out.reserve(std::min<size_t>(totals_.entries, end_ / sizeof(Record)));  // The number can be damaged.
    search(query, [&](const Entry & e) {
        // The key is the first text after the record.
        return out.push_back(static_cast<uint64_t>(e.key.data() - reinterpret_cast<const char *>(file_.bytes().data())) - sizeof(Record)), true;
    });
    return out;
}
Entry History::at(uint64_t place) const { return place < end_ ? read_record(file_.bytes().data() + place, end_ - place, 0).value_or(Entry{}) : Entry{}; }

Result<int64_t> History::append(const std::string & path, std::span<const Entry> entries, const Fn<void(Entry &)> & accept) {
    auto open = open_for_change(path);
    if (!open) return std::unexpected(open.error());
    auto & [file, head] = *open;
    std::string out;
    const auto  start = static_cast<off_t>(head.end);
    int64_t     last  = 0;
    for (Entry e : entries) {
        last  = e.id = e.id ? e.id : head.next_id;
        e.key = {};
        if (accept) accept(e);
        add_record(out, head, e);
    }
    if (auto w = write_all(file.fd, out.data(), out.size(), start); !w) return std::unexpected(w.error());
    if (!write_barrier(file.fd)) return os_error("write", path);
    if (auto w = write_all(file.fd, &head, sizeof head, 0); !w) return std::unexpected(w.error());
    return last;
}

Result<size_t> History::merge(const std::string & path, std::span<const Entry> entries, const Fn<void(Entry &)> & accept) {
    const auto old = open_for_change(path);
    if (!old) return std::unexpected(old.error());
    const auto map = MappedFile::from(old->file);
    if (!map) return std::unexpected(map.error());
    auto                                           all    = all_entries(map->bytes(), old->head.end);
    const size_t                                   before = all.size();
    std::set<std::pair<int64_t, std::string_view>> known;
    for (const Entry & e : all) known.emplace(e.created_ms, e.text);
    Header head;
    head.next_id = old->head.next_id;
    for (Entry e : entries) {
        if (!known.emplace(e.created_ms, e.text).second) continue;
        e.id  = head.next_id++;
        e.key = {};
        accept(e);
        all.push_back(e);
    }
    if (all.size() == before) return 0;
    std::ranges::stable_sort(all, {}, &Entry::created_ms);
    std::string out(sizeof head, '\0');
    for (const Entry & e : all) add_record(out, head, e);
    std::memcpy(out.data(), &head, sizeof head);
    if (auto done = write_file(path, out); !done) return std::unexpected(done.error());
    return all.size() - before;
}

Result<> History::rewrite(const std::string & path, const Fn<bool(Entry &)> & change) {
    const auto old = open_for_change(path);
    if (!old) return std::unexpected(old.error());
    const auto map = MappedFile::from(old->file);
    if (!map) return std::unexpected(map.error());
    Header head;
    head.next_id = old->head.next_id;  // An id never comes back.
    std::string out(sizeof head, '\0');
    for (Entry & e : all_entries(map->bytes(), old->head.end)) {
        const auto [text, app] = std::pair(e.text, e.app);
        if (!change(e)) continue;
        if (e.text != text) e.words = 0;  // Counts again.
        if (e.text != text || e.app != app) e.key = {};
        add_record(out, head, e);
    }
    std::memcpy(out.data(), &head, sizeof head);
    return write_file(path, out);
}

std::string HistoryStore::recording(const Entry & e) const {
    // The name comes from a file that another program can change, so it must not leave the folder.
    if (!e.audio.starts_with("rec-") || !e.audio.ends_with(".wav") || e.audio.contains('/')) return {};
    std::string path = std::format("{}/{}", recordings_, e.audio);
    const auto  info = file_info(path);
    return info && !info->link && !info->folder ? path : std::string();
}

void HistoryStore::keep_problem(std::string_view what, const Error * error) {
    // The page has one line for it. The reason is at the end, so the message keeps only the name of the file.
    if (error) problem_ = std::format("{}: {}", what, replace_all(error->message, folder_of(path_) + "/", "")), changed();
    else if (problem_.starts_with(what)) problem_.clear();
}
Result<int64_t> HistoryStore::add(const Entry & e, const Fn<void(Entry &)> & accept) {
    auto id = History::append(path_, { &e, 1 }, accept);
    keep_problem("Could not save transcript to history", id ? nullptr : &id.error());
    if (id) changed();
    return id;
}
Result<size_t> HistoryStore::merge(std::span<const Entry> entries, const Fn<void(Entry &)> & accept) {
    auto added = History::merge(path_, entries, accept);
    if (added && *added) changed();
    return added;
}
Result<> HistoryStore::rewrite(const Fn<bool(Entry &)> & change) {
    std::vector<std::string> gone;
    auto                     done = History::rewrite(path_, [&](Entry & e) {
        const std::string path = recording(e);
        if (change(e)) return true;
        if (!path.empty()) gone.push_back(path);
        return false;
    });
    if (!done) return done;
    for (const auto & path : gone) remove_file(path);
    changed();
    return {};
}
Result<> HistoryStore::retranscribed(int64_t id, const Text & t) {
    return rewrite([&](Entry & e) {
        if (e.id != id) return true;
        e.old_text = e.text, e.old_raw = e.raw, e.old_model = e.model, e.old_asr_ms = e.asr_ms;
        e.text = t.text, e.raw = t.raw, e.model = t.model, e.asr_ms = t.asr_ms, e.cleanup_ms = 0;
        return true;
    });
}
Result<> HistoryStore::undo(int64_t id) {
    return rewrite([&](Entry & e) {
        if (e.id != id || !e.can_undo()) return true;
        e.text = e.old_text, e.raw = e.old_raw, e.model = e.old_model, e.asr_ms = e.old_asr_ms;
        e.old_text = e.old_raw = e.old_model = {}, e.old_asr_ms = 0;
        return true;
    });
}
Result<> HistoryStore::remove(int64_t id) {
    return rewrite([&](Entry & e) { return e.id != id; });
}
Result<> HistoryStore::clear() {
    if (auto done = rewrite([](Entry &) { return false; }); !done) return done;  // The dictations stay, so their recordings stay too.
    remove_unreadable(std::numeric_limits<int64_t>::max());
    for (const FileInfo & f : list_folder(recordings_))
        if (f.name.starts_with("rec-") && !f.folder) remove_file(std::format("{}/{}", recordings_, f.name));
    return {};
}
std::vector<FileInfo> HistoryStore::unreadable() const {
    auto out = list_folder(folder_of(path_));
    std::erase_if(out, [name = file_name(path_) + std::string(kUnreadable)](const FileInfo & f) { return f.folder || !f.name.starts_with(name); });
    return out;
}
void HistoryStore::remove_unreadable(int64_t before_ms) const {
    for (const FileInfo & f : unreadable())
        if (f.modified_ms < before_ms) remove_file(std::format("{}/{}", folder_of(path_), f.name));
}
Result<> HistoryStore::remove_before(int64_t created_ms) {
    remove_unreadable(created_ms);  // The last change of such a file is not older than its entries.
    auto done = open().and_then([&](const History & now) {
        // Most calls remove nothing, so look before the rewrite.
        bool any = false;
        now.search({}, [&](const Entry & e) { return any = e.created_ms > 0 && e.created_ms < created_ms, !any; });
        return any ? rewrite([&](Entry & e) { return e.created_ms <= 0 || e.created_ms >= created_ms; }) : Result<>{};
    });
    keep_problem("Could not clean up old history", done ? nullptr : &done.error());
    return done;
}
Result<> HistoryStore::forget_recordings(std::span<const std::string> names) {
    if (names.empty()) return {};
    return rewrite([&](Entry & e) {
        if (std::ranges::contains(names, e.audio)) e.audio = {}, e.audio_bytes = 0;
        return true;
    });
}

}  // namespace cex
