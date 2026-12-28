#include "archive.hpp"

#include "../base/files.hpp"
#include "../base/text.hpp"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <zlib.h>

#include <algorithm>
#include <cstring>
#include <set>

namespace cex::release {
namespace {

constexpr uint64_t kMaxUnpacked = 1 << 30;

// The records of the format. The numbers are little-endian, as in the memory of a Mac.
struct [[gnu::packed]] Sizes {
    uint32_t checksum, packed, unpacked;
    bool     operator==(const Sizes &) const = default;
};
struct [[gnu::packed]] Local {  // Before the data of each file.
    uint32_t magic;
    uint16_t needs, flags, method;
    uint32_t time;
    Sizes    sizes;
    uint16_t name, extra;
};
struct [[gnu::packed]] Central {  // The list at the end.
    uint32_t magic;
    uint16_t made_by, needs, flags, method;
    uint32_t time;
    Sizes    sizes;
    uint16_t name, extra, comment, disk, internal, dos_mode, mode;
    uint32_t offset;
};
struct [[gnu::packed]] End {
    uint32_t magic, disks;
    uint16_t count_here, count;
    uint32_t size, offset;
    uint16_t comment;
};
static_assert(sizeof(Local) == 30 && sizeof(Central) == 46 && sizeof(End) == 22);
constexpr uint32_t kLocal = 0x04034b50, kCentral = 0x02014b50, kEnd = 0x06054b50;
constexpr uint16_t kPacked = 8, kSizesFollow = 8, kKnownFlags = 0x080e;  // Also UTF-8 names, and the level of the compression.

// Takes parts from the front. A part that is not there is empty, and clears `ok`.
struct Input {
    std::string_view rest;
    bool             ok = true;

    std::string_view take(size_t n) {
        ok = ok && n <= rest.size();
        const auto part = rest.substr(0, ok ? n : 0);
        rest.remove_prefix(part.size());
        return part;
    }
    template <class Record> Record read() {
        Record     r{};
        const auto bytes = take(sizeof r);
        return std::memcpy(&r, bytes.data(), bytes.size()), r;
    }
};

std::optional<End> find_end(std::string_view bytes) {
    for (size_t tail = sizeof(End); tail <= std::min<size_t>(bytes.size(), sizeof(End) + 0xFFFF); ++tail) {
        const End e = Input{ bytes.substr(bytes.size() - tail) }.read<End>();
        if (e.magic != kEnd || e.comment != tail - sizeof(End)) continue;
        const bool sane = e.disks == 0 && e.count == e.count_here && e.count > 0 && e.count <= 1 << 15 && e.size <= 16 << 20 && uint64_t{ e.offset } + e.size == bytes.size() - tail;
        return sane ? std::optional(e) : std::nullopt;
    }
    return {};
}

// Times and user ids are fine. Other extra fields can change the name or the size of a file.
bool is_plain(std::string_view extra) {
    Input in{ extra };
    while (in.ok && !in.rest.empty()) {
        const auto kind = in.read<uint16_t>();
        in.take(in.read<uint16_t>());
        if (kind != 0x5855 && kind != 0x5455 && kind != 0x7875 && kind != 0x7855) return false;
    }
    return in.ok;
}

bool is_clean(std::string_view s) {
    if (s.empty() || s.size() > 1024 || !valid_utf8(s) || s.find_first_of("\\:") != s.npos) return false;
    for (size_t i = 0; i < s.size();)
        if (const char32_t c = next_char(s, i); c < ' ' || (c >= 0x7F && c < 0xA0)) return false;
    return true;
}
bool is_path(std::string_view s) {
    const auto parts = split(s, '/');
    return is_clean(s) && parts.size() <= 64 && std::ranges::all_of(parts, [](std::string_view p) { return !p.empty() && p != "." && p != ".." && p.size() <= 255; });
}
// `depth` is the number of folders between the bundle and the link.
bool stays_inside(std::string_view target, ptrdiff_t depth) {
    if (!is_clean(target) || target.starts_with('/')) return false;
    bool down = false;
    for (const std::string_view part : split(target, '/')) {
        if (part == "..") {
            // After a step down, ".." can leave through another link.
            if (depth-- == 0 || down) return false;
        } else {
            down = down || (!part.empty() && part != ".");
        }
    }
    return true;
}

// Writes the data of one file, and compares the size and the checksum.
bool write_contents(int fd, const ArchiveFile & f) {
    uLong      sum = 0;
    size_t     at  = 0;
    const auto add = [&](const char * data, size_t n) {
        if (n > f.size - at || !write_all(fd, data, n, static_cast<off_t>(at))) return false;
        sum = ::crc32(sum, reinterpret_cast<const Bytef *>(data), static_cast<uInt>(n));
        at += n;
        return true;
    };
    if (!f.packed) return add(f.data.data(), f.data.size()) && at == f.size && sum == f.checksum;

    z_stream z{};
    z.next_in  = reinterpret_cast<Bytef *>(const_cast<char *>(f.data.data()));
    z.avail_in = static_cast<uInt>(f.data.size());
    if (::inflateInit2(&z, -MAX_WBITS) != Z_OK) return false;
    const Defer       end([&] { ::inflateEnd(&z); });
    std::vector<char> block(256 << 10);
    int               state = Z_OK;
    while (state == Z_OK) {
        z.next_out  = reinterpret_cast<Bytef *>(block.data());
        z.avail_out = static_cast<uInt>(block.size());
        state       = ::inflate(&z, Z_NO_FLUSH);
        if (!add(block.data(), block.size() - z.avail_out)) return false;
    }
    return state == Z_STREAM_END && z.avail_in == 0 && at == f.size && sum == f.checksum;
}

}  // namespace

Checked<std::vector<ArchiveFile>> read_archive(std::string_view bytes, std::string_view bundle) {
    const std::unexpected damaged(Fault::archive), bad_path(Fault::path), bad_link(Fault::link);
    const auto            end = find_end(bytes);
    if (!end) return damaged;
    Input                                 files{ bytes.substr(0, end->offset) }, list{ bytes.substr(end->offset, end->size) };
    std::vector<ArchiveFile>              out;
    std::set<std::string>                 names;    // In lowercase, because the disk does not see the case.
    std::set<std::string, std::less<>>    folders;
    uint64_t                              total = 0;
    for (int i = 0; i < end->count; ++i) {
        const size_t start = end->offset - files.rest.size();
        const auto   c     = list.read<Central>();
        const auto   name = list.take(c.name), extra = list.take(c.extra);
        list.take(c.comment);
        const auto l          = files.read<Local>();
        const auto local_name = files.take(l.name), local_extra = files.take(l.extra), data = files.take(c.sizes.packed);
        if (!list.ok || !files.ok || c.magic != kCentral || l.magic != kLocal || c.offset != start || c.disk != 0) return damaged;
        if (c.flags != l.flags || c.method != l.method || (c.flags & ~kKnownFlags) || (c.method != 0 && c.method != kPacked) || !is_plain(extra) || !is_plain(local_extra)) return damaged;
        if (name != local_name) return bad_path;
        // A program that writes the archive as a stream puts the sizes after the data, and zeros before it.
        if (!(l.sizes == c.sizes) && !((c.flags & kSizesFollow) && l.sizes == Sizes{})) return damaged;
        if (c.flags & kSizesFollow) {
            if (files.rest.starts_with("PK\x07\x08")) files.take(4);
            if (!(files.read<Sizes>() == c.sizes)) return damaged;
        }

        ArchiveFile f{ .data = data, .packed = c.method == kPacked, .executable = (c.mode & 0111) != 0, .size = c.sizes.unpacked, .checksum = c.sizes.checksum };
        switch (c.mode & S_IFMT) {
            case S_IFREG: f.kind = ArchiveFile::file; break;
            case S_IFDIR: f.kind = ArchiveFile::folder; break;
            case S_IFLNK: f.kind = ArchiveFile::link; break;
            default:      return damaged;
        }
        const bool folder = f.kind == ArchiveFile::folder;
        if ((c.mode & (S_ISUID | S_ISGID | S_ISVTX)) || folder != name.ends_with('/') || (folder && f.size) || (!f.packed && f.size != data.size())) return damaged;
        if ((total += f.size) > kMaxUnpacked) return std::unexpected(Fault::size);

        f.path = name.substr(0, name.size() - folder);
        const std::string_view root = std::string_view(f.path).substr(0, f.path.find('/'));
        if (!is_path(f.path) || !names.insert(lower(f.path)).second) return bad_path;
        // The Finder data of a file. A signed app has none, and the unpacked app does not get it.
        if (root == "__MACOSX") continue;
        if (root != bundle) return bad_path;
        // Each folder comes before its files. So no file gets to its place through a link.
        const size_t slash = f.path.rfind('/');
        if (slash == f.path.npos ? !folder : !folders.contains(std::string_view(f.path).substr(0, slash))) return bad_link;
        if (folder) folders.insert(f.path);
        if (f.kind == ArchiveFile::link && (f.packed || !stays_inside(data, std::ranges::count(f.path, '/') - 1))) return bad_link;
        out.push_back(std::move(f));
    }
    return files.rest.empty() && list.rest.empty() ? Checked<std::vector<ArchiveFile>>(std::move(out)) : damaged;
}

Checked<> unpack(std::span<const ArchiveFile> files, const std::string & folder) {
    const std::unexpected failed(Fault::io);
    for (const ArchiveFile & f : files) {
        const std::string to = folder + "/" + f.path;
        if (f.kind == ArchiveFile::folder) {
            if (::mkdir(to.c_str(), 0755) != 0) return failed;
        } else if (f.kind == ArchiveFile::link) {
            if (::symlink(std::string(f.data).c_str(), to.c_str()) != 0) return failed;
        } else {
            const Fd out(::open(to.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, f.executable ? 0755 : 0644));
            if (!out) return failed;
            if (!write_contents(out.fd, f)) return std::unexpected(Fault::archive);
        }
    }
    return {};
}

}  // namespace cex::release
