#include "files.hpp"

#include "text.hpp"

#include <CommonCrypto/CommonDigest.h>
#include <dirent.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <climits>
#include <cstring>

namespace cex {
namespace {
FileInfo info_of(std::string name, const struct stat & st) {
    return { std::move(name), st.st_size, st.st_mtimespec.tv_sec * 1000 + st.st_mtimespec.tv_nsec / 1'000'000, S_ISDIR(st.st_mode), S_ISLNK(st.st_mode) };
}
}  // namespace

Fd::~Fd() {
    if (fd >= 0) ::close(fd);
}

std::unexpected<Error> os_error(std::string_view verb, const std::string & path) { return fail("cannot {} {}: {}", verb, path, std::strerror(errno)); }

Result<MappedFile> MappedFile::from(const Fd & file) {
    struct stat st{};
    MappedFile  m;
    if (::fstat(file.fd, &st) != 0) return fail("cannot read a file: {}", std::strerror(errno));
    if (st.st_size == 0) return m;
    // Not MAP_PRIVATE: for a file with many pages in the cache, the kernel then works for some milliseconds and blocks the file.
    void * p = ::mmap(nullptr, static_cast<size_t>(st.st_size), PROT_READ, MAP_SHARED, file.fd, 0);
    if (p == MAP_FAILED) return fail("cannot map a file: {}", std::strerror(errno));
    m.data_ = { static_cast<const uint8_t *>(p), static_cast<size_t>(st.st_size) };
    return m;
}
Result<MappedFile> MappedFile::open(const std::string & path) {
    const Fd file(::open(path.c_str(), O_RDONLY | O_CLOEXEC));
    return file ? from(file) : os_error("open", path);
}
MappedFile::~MappedFile() {
    if (!data_.empty()) ::munmap(const_cast<uint8_t *>(data_.data()), data_.size());
}

Result<std::string> read_file(const std::string & path, size_t max_bytes) {
    const Fd file(::open(path.c_str(), O_RDONLY | O_CLOEXEC));
    struct stat st{};
    if (!file || ::fstat(file.fd, &st) != 0) return os_error("open", path);
    if (S_ISDIR(st.st_mode)) return fail("{} is a folder", path);
    if (static_cast<size_t>(st.st_size) > max_bytes) return fail("{} is larger than {} bytes", path, max_bytes);
    std::string out(static_cast<size_t>(st.st_size), '\0');
    size_t      at = 0;
    for (;;) {  // A pipe or a growing file has more data than `st_size`.
        if (at == out.size()) out.resize(at + 4096);
        const ssize_t n = ::read(file.fd, out.data() + at, out.size() - at);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) return os_error("read", path);
        if (n == 0) break;
        if ((at += static_cast<size_t>(n)) > max_bytes) return fail("{} is larger than {} bytes", path, max_bytes);
    }
    out.resize(at);
    return out;
}

Result<> write_all(int fd, const void * data, size_t n, off_t at) {
    for (auto p = static_cast<const char *>(data); n > 0;) {
        const ssize_t w = ::pwrite(fd, p, n, at);
        if (w < 0 && errno == EINTR) continue;
        if (w <= 0) return fail("cannot write: {}", std::strerror(errno));
        p += w, at += w, n -= static_cast<size_t>(w);
    }
    return {};
}

// A server or a memory card does not always know the barrier.
bool write_barrier(int fd) { return ::fcntl(fd, F_BARRIERFSYNC) == 0 || ::fsync(fd) == 0; }

Result<> write_file(const std::string & path, std::string_view data, mode_t mode) {
    std::string temp = path + ".XXXXXX";
    const Fd    file(::mkstemp(temp.data()));
    if (!file) return os_error("write", path);
    (void)::fchmod(file.fd, mode);  // The file already has 0600, and some disks do not have modes.
    if (!write_all(file.fd, data.data(), data.size(), 0) || !write_barrier(file.fd) || ::rename(temp.c_str(), path.c_str()) != 0) {
        const auto error = os_error("write", path);
        ::unlink(temp.c_str());
        return error;
    }
    return {};
}

std::optional<FileInfo> file_info(const std::string & path) {
    struct stat st{};
    return ::lstat(path.c_str(), &st) == 0 ? std::optional(info_of(file_name(path), st)) : std::nullopt;
}
bool file_exists(const std::string & path) { return ::access(path.c_str(), F_OK) == 0; }

std::vector<FileInfo> list_folder(const std::string & path) {
    std::vector<FileInfo>                           out;
    const std::unique_ptr<DIR, decltype(&closedir)> dir(::opendir(path.c_str()), closedir);
    while (const dirent * e = dir ? ::readdir(dir.get()) : nullptr) {
        const std::string_view name(e->d_name, e->d_namlen);
        struct stat            st{};
        if (name != "." && name != ".." && ::fstatat(::dirfd(dir.get()), e->d_name, &st, AT_SYMLINK_NOFOLLOW) == 0) out.push_back(info_of(std::string(name), st));
    }
    std::ranges::sort(out, {}, &FileInfo::name);
    return out;
}

Result<> make_folders(const std::string & path) {
    if (path.empty() || ::mkdir(path.c_str(), 0700) == 0) return {};
    if (errno == EEXIST) {
        struct stat st{};
        if (::stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode)) return {};
        return fail("{} is not a folder", path);
    }
    if (errno != ENOENT) return os_error("make the folder", path);
    if (const auto ok = make_folders(folder_of(path)); !ok) return ok;
    return ::mkdir(path.c_str(), 0700) == 0 || errno == EEXIST ? Result<>() : os_error("make the folder", path);
}

bool remove_file(const std::string & path) { return ::unlink(path.c_str()) == 0; }

Result<> remove_tree(const std::string & path) {
    const auto info = file_info(path);
    if (!info) return {};
    if (!info->folder) return remove_file(path) ? Result<>() : os_error("delete", path);
    for (const FileInfo & f : list_folder(path))
        if (const auto ok = remove_tree(path + "/" + f.name); !ok) return ok;
    return ::rmdir(path.c_str()) == 0 ? Result<>() : os_error("delete", path);
}

std::string file_name(std::string_view path) {
    while (path.size() > 1 && path.ends_with('/')) path.remove_suffix(1);
    const size_t slash = path.rfind('/');
    return std::string(slash == path.npos || path.size() == 1 ? path : path.substr(slash + 1));
}
std::string folder_of(std::string_view path) {
    while (path.size() > 1 && path.ends_with('/')) path.remove_suffix(1);
    const size_t slash = path.rfind('/');
    return std::string(slash == path.npos ? "" : path.substr(0, std::max<size_t>(slash, 1)));
}
std::string extension(std::string_view path) {
    const std::string name = file_name(path);
    const size_t      dot  = name.rfind('.');
    return dot == name.npos || dot == 0 ? "" : lower_ascii(std::string_view(name).substr(dot + 1));
}
std::string real_path(const std::string & path) {
    char out[PATH_MAX];
    return ::realpath(path.c_str(), out) ? out : "";
}

struct Sha256::State {
    CC_SHA256_CTX context;
};
Sha256::Sha256() : state_(std::make_unique<State>()) { CC_SHA256_Init(&state_->context); }
Sha256::~Sha256() = default;
Sha256 & Sha256::add(std::string_view data) {
    for (; !data.empty(); data.remove_prefix(std::min<size_t>(data.size(), 1u << 30)))
        CC_SHA256_Update(&state_->context, data.data(), static_cast<CC_LONG>(std::min<size_t>(data.size(), 1u << 30)));
    return *this;
}
std::string Sha256::finish() {
    unsigned char digest[CC_SHA256_DIGEST_LENGTH];
    CC_SHA256_Final(digest, &state_->context);
    std::string out;
    for (const unsigned char b : digest) std::format_to(std::back_inserter(out), "{:02x}", b);
    return out;
}
std::string sha256(std::string_view data) { return Sha256().add(data).finish(); }

}  // namespace cex
