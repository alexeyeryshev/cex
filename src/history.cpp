#include "history.hpp"

#include <CoreFoundation/CoreFoundation.h>
#include <arm_neon.h>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <bit>
#include <cerrno>
#include <cstring>
#include <memory>
#include <utility>

namespace cex {
namespace {

struct Header {
    char     magic[8] = { 'C', 'E', 'X', 'L', 'O', 'G', '1', '\n' };
    uint64_t end = sizeof(Header), entries = 0, words = 0;
    int64_t  next_id = 1;
    uint64_t reserved[3] = {};
};
static_assert(sizeof(Header) == 64);

// Followed by key, text, app, raw, model, padding to 8 bytes, and a copy of `size` for the backward walk.
struct Record {
    uint64_t size;
    int64_t  id, created_ms;
    uint32_t audio_ms, asr_ms, words, key, text, app, raw, model;
};
static_assert(sizeof(Record) == 56);

std::string os_error(const std::string & what, const std::string & path) { return what + " " + path + ": " + std::strerror(errno); }

struct Fd {
    int fd;
    ~Fd() { if (fd >= 0) ::close(fd); }
};

bool write_all(int fd, const void * data, size_t n, off_t at) {
    for (auto p = static_cast<const char *>(data); n > 0;) {
        const ssize_t w = ::pwrite(fd, p, n, at);
        if (w < 0 && errno == EINTR) continue;
        if (w <= 0) return false;
        p += w; at += w; n -= static_cast<size_t>(w);
    }
    return true;
}

bool ascii_word(unsigned char c) { return (c >= '0' && c <= '9') || ((c | 32) >= 'a' && (c | 32) <= 'z'); }

std::string fold_ascii(std::string_view s) {
    std::string out;
    out.reserve(s.size() + 2);
    bool gap = true;
    for (const unsigned char c : s) {
        if (ascii_word(c)) {
            if (std::exchange(gap, false)) out += ' ';
            out += static_cast<char>(c >= 'A' && c <= 'Z' ? c | 32 : c);
        } else {
            gap = true;
        }
    }
    if (!out.empty()) out += ' ';
    return out;
}

// True if `needle` (which starts with a space) is in `hay`.
bool contains(std::string_view hay, std::string_view needle) {
    if (needle.size() < 2 || hay.size() < needle.size()) return false;
    const char *      p = hay.data();
    const size_t      last = hay.size() - needle.size();
    const uint8x16_t  c0 = vdupq_n_u8(static_cast<uint8_t>(needle[0])), c1 = vdupq_n_u8(static_cast<uint8_t>(needle[1]));
    const uint8x16_t  cn = vdupq_n_u8(static_cast<uint8_t>(needle.back()));
    size_t            i = 0;
    for (; i + 16 + needle.size() <= hay.size() + 1; i += 16) {
        const auto at = [&](size_t k) { return vld1q_u8(reinterpret_cast<const uint8_t *>(p + i + k)); };
        const uint8x16_t hit = vandq_u8(vandq_u8(vceqq_u8(at(0), c0), vceqq_u8(at(1), c1)), vceqq_u8(at(needle.size() - 1), cn));
        uint64_t bits = vget_lane_u64(vreinterpret_u64_u8(vshrn_n_u16(vreinterpretq_u16_u8(hit), 4)), 0);
        for (; bits; bits &= ~(uint64_t{ 0xF } << (std::countr_zero(bits) & ~3)))
            if (!std::memcmp(p + i + (std::countr_zero(bits) >> 2), needle.data(), needle.size())) return true;
    }
    for (; i <= last; ++i)
        if (!std::memcmp(p + i, needle.data(), needle.size())) return true;
    return false;
}

// Splits a query like Blood Hex: ASCII punctuation separates tokens, and all tokens must match.
std::vector<std::string> needles(std::string_view query) {
    std::vector<std::string> out;
    for (size_t i = 0; i < query.size();) {
        const auto word = [&](size_t k) { const auto c = static_cast<unsigned char>(query[k]); return ascii_word(c) || c == '_' || c >= 0x80; };
        if (!word(i)) { ++i; continue; }
        size_t end = i;
        while (end < query.size() && word(end)) ++end;
        std::string f = fold(query.substr(i, end - i));
        if (!f.empty()) {
            f.pop_back();  // Without the last space, the final word matches as a prefix.
            out.push_back(std::move(f));
        } else {
            out.emplace_back();  // Only symbols: matches nothing.
        }
        i = end;
    }
    std::ranges::sort(out, std::greater{}, &std::string::size);  // The longest word rejects fastest.
    return out;
}

}  // namespace

std::string fold(std::string_view s) {
    if (std::ranges::none_of(s, [](char c) { return static_cast<unsigned char>(c) >= 0x80; })) return fold_ascii(s);

    const std::unique_ptr<const void, decltype(&CFRelease)> source(
        CFStringCreateWithBytes(nullptr, reinterpret_cast<const UInt8 *>(s.data()), static_cast<CFIndex>(s.size()), kCFStringEncodingUTF8, false), CFRelease);
    if (!source) return fold_ascii(s);  // Not valid UTF-8.
    const std::unique_ptr<__CFString, decltype(&CFRelease)> m(CFStringCreateMutableCopy(nullptr, 0, static_cast<CFStringRef>(source.get())), CFRelease);
    CFStringFold(m.get(), kCFCompareCaseInsensitive | kCFCompareDiacriticInsensitive, nullptr);
    const CFIndex        n = CFStringGetLength(m.get());
    std::vector<UniChar> units(static_cast<size_t>(n));
    CFStringGetCharacters(m.get(), { 0, n }, units.data());
    const CFCharacterSetRef alnum = CFCharacterSetGetPredefined(kCFCharacterSetAlphaNumeric);
    std::vector<UniChar>    words;
    bool                    gap = true;
    for (size_t i = 0; i < units.size(); ++i) {
        const bool pair = CFStringIsSurrogateHighCharacter(units[i]) && i + 1 < units.size() && CFStringIsSurrogateLowCharacter(units[i + 1]);
        const UTF32Char c = pair ? CFStringGetLongCharacterForSurrogatePair(units[i], units[i + 1]) : units[i];
        if (CFCharacterSetIsLongCharacterMember(alnum, c)) {
            if (std::exchange(gap, false)) words.push_back(' ');
            words.push_back(units[i]);
            if (pair) words.push_back(units[i + 1]);
        } else {
            gap = true;
        }
        i += pair;
    }
    if (words.empty()) return {};
    words.push_back(' ');
    const std::unique_ptr<const void, decltype(&CFRelease)> joined(CFStringCreateWithCharacters(nullptr, words.data(), static_cast<CFIndex>(words.size())), CFRelease);
    std::string out(words.size() * 3 + 1, '\0');
    CFIndex     used = 0;
    CFStringGetBytes(static_cast<CFStringRef>(joined.get()), { 0, static_cast<CFIndex>(words.size()) }, kCFStringEncodingUTF8, '?', false,
                     reinterpret_cast<UInt8 *>(out.data()), static_cast<CFIndex>(out.size()), &used);
    out.resize(static_cast<size_t>(used));
    return out;
}

uint32_t count_words(std::string_view text) {
    uint32_t n = 0;
    bool     gap = true;
    for (const char c : text) {
        const bool space = c == ' ' || (c >= '\t' && c <= '\r');
        n += gap && !space;
        gap = space;
    }
    return n;
}

std::expected<History, History::Error> History::open(const std::string & path) {
    History  h;
    const Fd file{ ::open(path.c_str(), O_RDONLY | O_CLOEXEC) };
    if (file.fd < 0) {
        if (errno == ENOENT) return h;  // No dictations yet.
        return std::unexpected(os_error("cannot open", path));
    }
    struct stat st{};
    if (::flock(file.fd, LOCK_SH) != 0 || ::fstat(file.fd, &st) != 0) return std::unexpected(os_error("cannot read", path));
    if (st.st_size == 0) return h;  // A crash stopped the first append before the header.
    if (static_cast<size_t>(st.st_size) < sizeof(Header)) return std::unexpected(path + " is not a Cex history file");
    h.size_  = static_cast<size_t>(st.st_size);
    void * m = ::mmap(nullptr, h.size_, PROT_READ, MAP_PRIVATE, file.fd, 0);
    if (m == MAP_FAILED) return std::unexpected(os_error("cannot map", path));
    h.map_ = static_cast<const uint8_t *>(m);
    Header head;
    std::memcpy(&head, h.map_, sizeof head);
    if (std::memcmp(head.magic, Header{}.magic, 8) || head.end < sizeof(Header) || head.end > h.size_)
        return std::unexpected(path + " is not a Cex history file, or it is damaged");
    h.end_    = head.end;
    h.totals_ = { head.entries, head.words };
    return h;
}

History::History(History && o) noexcept
    : map_(std::exchange(o.map_, nullptr)), size_(std::exchange(o.size_, 0)), end_(std::exchange(o.end_, 0)), totals_(o.totals_) {}

History::~History() {
    if (map_) ::munmap(const_cast<uint8_t *>(map_), size_);
}

void History::search(std::string_view query, size_t limit, const std::function<void(const EntryView &)> & visit) const {
    const auto want = needles(query);
    for (size_t at = end_, found = 0; at > sizeof(Header) && found < limit;) {
        uint64_t size;
        std::memcpy(&size, map_ + at - 8, 8);
        if (size < sizeof(Record) + 8 || size > at - sizeof(Header)) return;  // Damaged: stop at the last good record.
        const uint8_t * p = map_ + at - size;
        Record          r;
        std::memcpy(&r, p, sizeof r);
        const uint64_t body = uint64_t{ r.key } + r.text + r.app + r.raw + r.model;
        if (r.size != size || body > size - sizeof(Record) - 8) return;
        at -= size;
        const char *           s   = reinterpret_cast<const char *>(p) + sizeof r;
        const std::string_view key{ s, r.key };
        if (!std::ranges::all_of(want, [&](const std::string & n) { return contains(key, n); })) continue;
        EntryView e{ r.id, r.created_ms, r.audio_ms, r.asr_ms, r.words, key, {}, {}, {}, {} };
        s += r.key;
        for (auto [view, n] : { std::pair{ &e.text, r.text }, { &e.app, r.app }, { &e.raw, r.raw }, { &e.model, r.model } }) {
            *view = { s, n };
            s += n;
        }
        ++found;
        visit(e);
    }
}

std::expected<void, History::Error> History::append(const std::string & path, const std::vector<Entry> & entries) {
    const Fd file{ ::open(path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0600) };
    if (file.fd < 0 || ::flock(file.fd, LOCK_EX) != 0) return std::unexpected(os_error("cannot open", path));
    struct stat st{};
    Header      head;
    if (::fstat(file.fd, &st) != 0) return std::unexpected(os_error("cannot read", path));
    if (st.st_size != 0) {
        if (::pread(file.fd, &head, sizeof head, 0) != sizeof head || std::memcmp(head.magic, Header{}.magic, 8) ||
            head.end < sizeof(Header) || head.end > static_cast<uint64_t>(st.st_size))
            return std::unexpected(path + " is not a Cex history file, or it is damaged");
    } else if (!write_all(file.fd, &head, sizeof head, 0)) {  // An empty history is valid before the first record.
        return std::unexpected(os_error("cannot write", path));
    }
    std::string out;
    const auto  start = static_cast<off_t>(head.end);
    for (const Entry & e : entries) {
        // The two spaces between the text key and the app key prevent a match across both.
        const std::string key = fold(e.text) + fold(e.app);
        const size_t      body = key.size() + e.text.size() + e.app.size() + e.raw.size() + e.model.size();
        const size_t      size = sizeof(Record) + (body + 7) / 8 * 8 + 8;
        const Record      r{ size, e.id ? e.id : head.next_id, e.created_ms, e.audio_ms, e.asr_ms, e.words,
                             static_cast<uint32_t>(key.size()), static_cast<uint32_t>(e.text.size()), static_cast<uint32_t>(e.app.size()),
                             static_cast<uint32_t>(e.raw.size()), static_cast<uint32_t>(e.model.size()) };
        const size_t      at = out.size();
        out.append(reinterpret_cast<const char *>(&r), sizeof r).append(key).append(e.text).append(e.app).append(e.raw).append(e.model);
        out.resize(at + size - 8);
        out.append(reinterpret_cast<const char *>(&r.size), 8);
        head.end += size;
        head.entries += 1;
        head.words += e.words;
        head.next_id = std::max(head.next_id, r.id + 1);
    }
    if (!write_all(file.fd, out.data(), out.size(), start) || ::fcntl(file.fd, F_BARRIERFSYNC) == -1 ||
        !write_all(file.fd, &head, sizeof head, 0))
        return std::unexpected(os_error("cannot write", path));
    return {};
}

}  // namespace cex
