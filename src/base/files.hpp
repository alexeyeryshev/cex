// Files and folders. Every write goes to a new file that then replaces the old file, so a crash keeps one of them.
#pragma once
#include "core.hpp"

#include <span>
#include <sys/types.h>

namespace cex {

struct Fd : NoCopy {
    int fd = -1;
    explicit Fd(int f = -1) : fd(f) {}
    Fd(Fd && o) noexcept : fd(std::exchange(o.fd, -1)) {}
    Fd & operator=(Fd && o) noexcept { return std::swap(fd, o.fd), *this; }
    ~Fd();
    explicit operator bool() const { return fd >= 0; }
};

// A read-only view of a file. An empty file gives an empty view.
class MappedFile : NoCopy {
  public:
    static Result<MappedFile> open(const std::string & path);
    static Result<MappedFile> from(const Fd & file);
    MappedFile() = default;
    MappedFile(MappedFile && o) noexcept : data_(std::exchange(o.data_, {})) {}
    MappedFile & operator=(MappedFile && o) noexcept { return std::swap(data_, o.data_), *this; }
    ~MappedFile();
    [[nodiscard]] std::span<const uint8_t> bytes() const { return data_; }
    [[nodiscard]] std::string_view         text() const { return { reinterpret_cast<const char *>(data_.data()), data_.size() }; }

  private:
    std::span<const uint8_t> data_;
};

struct FileInfo {
    std::string name;  // Without the folder.
    int64_t     size = 0, modified_ms = 0;
    bool        folder = false, link = false;
};

// "cannot VERB PATH: REASON", with the reason from errno.
std::unexpected<Error> os_error(std::string_view verb, const std::string & path);

Result<std::string>     read_file(const std::string & path, size_t max_bytes = SIZE_MAX);
Result<>                write_file(const std::string & path, std::string_view data, mode_t mode = 0600);
Result<>                write_all(int fd, const void * data, size_t n, off_t at);
bool write_barrier(int fd);  // After a power failure, the disk does not have later data without the data before this call.
std::optional<FileInfo> file_info(const std::string & path);  // Does not follow a link.
bool                    file_exists(const std::string & path);
std::vector<FileInfo>   list_folder(const std::string & path);  // Sorted by name, without "." and "..".
Result<>                make_folders(const std::string & path);  // Private folders: mode 0700.
bool                    remove_file(const std::string & path);
Result<>                remove_tree(const std::string & path);  // Does not follow links.
std::string             file_name(std::string_view path);       // The last part of a path.
std::string             folder_of(std::string_view path);
std::string             extension(std::string_view path);  // Lowercase, without the dot.
std::string             real_path(const std::string & path);  // Empty if the path does not exist.

// SHA-256 as 64 hexadecimal digits.
class Sha256 : NoCopy {
  public:
    Sha256();
    ~Sha256();
    Sha256 &    add(std::string_view data);
    std::string finish();

  private:
    struct State;
    std::unique_ptr<State> state_;
};
std::string sha256(std::string_view data);

}  // namespace cex
