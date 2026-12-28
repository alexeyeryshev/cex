#include "private_file.hpp"

#include <cstdlib>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace cex {

Result<> write_private(const std::string & path, std::string_view data) {
    const std::string name = file_name(path), temp = std::format(".{}.{:08x}", name, ::arc4random());
    const Fd          folder(::open(folder_of(path).c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC));
    struct stat       st{};
    if (!folder) return os_error("open the folder of", path);
    if (path.contains('\0') || path.ends_with('/') || (::fstatat(folder.fd, name.c_str(), &st, AT_SYMLINK_NOFOLLOW) == 0 && !S_ISREG(st.st_mode))) return fail("{} is not a file", path);
    // All steps use the open folder, so nobody can change the folder between them.
    const Fd file(::openat(folder.fd, temp.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600));
    if (!file || !write_all(file.fd, data.data(), data.size(), 0) || !write_barrier(file.fd) || ::renameat(folder.fd, temp.c_str(), folder.fd, name.c_str()) != 0) {
        const auto error = os_error("write", path);
        ::unlinkat(folder.fd, temp.c_str(), 0);
        return error;
    }
    return {};
}

Result<std::string> read_private(const std::string & path, size_t max_bytes) {
    const Fd    file(::open(path.c_str(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC));
    struct stat st{};
    if (!file || ::fstat(file.fd, &st) != 0) return os_error("open", path);
    if (!S_ISREG(st.st_mode) || path.contains('\0')) return fail("{} is not a file", path);
    if (static_cast<size_t>(st.st_size) > max_bytes) return fail("{} is larger than {} bytes", path, max_bytes);
    std::string   data(static_cast<size_t>(st.st_size), '\0');
    const ssize_t n = ::pread(file.fd, data.data(), data.size(), 0);
    if (n < 0) return os_error("read", path);
    data.resize(static_cast<size_t>(n));
    return data;
}

Result<OwnedFile> OwnedFile::take(std::string path) {
    struct stat st{};
    if (::lstat(path.c_str(), &st) != 0) return os_error("find", path);
    return OwnedFile(std::move(path), { st.st_dev, st.st_ino });
}
OwnedFile::~OwnedFile() {
    struct stat st{};
    if (!path_.empty() && ::lstat(path_.c_str(), &st) == 0 && Id(st.st_dev, st.st_ino) == id_) ::unlink(path_.c_str());
}

}  // namespace cex
