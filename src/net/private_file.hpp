// Small private files that other programs find by their path, such as the address of a local server. A link at the path
// or in place of its folder is refused, because it can point to a file of somebody else.
#pragma once
#include "../base/files.hpp"

namespace cex {

// Writes a file that only this user can read. A new file replaces the old file.
Result<> write_private(const std::string & path, std::string_view data);
// Reads a normal file. Refuses links, pipes, folders, and files of more than `max_bytes`.
Result<std::string> read_private(const std::string & path, size_t max_bytes);

// A file or a socket that this process made. The destructor deletes it, but not another file that took its place.
class OwnedFile : NoCopy {
  public:
    static Result<OwnedFile> take(std::string path);
    OwnedFile(OwnedFile && o) noexcept : path_(std::exchange(o.path_, {})), id_(o.id_) {}
    OwnedFile & operator=(OwnedFile && o) noexcept { return std::swap(path_, o.path_), std::swap(id_, o.id_), *this; }
    ~OwnedFile();
    [[nodiscard]] const std::string & path() const { return path_; }

  private:
    using Id = std::pair<dev_t, ino_t>;
    OwnedFile(std::string path, Id id) : path_(std::move(path)), id_(id) {}
    std::string path_;
    Id          id_;
};

}  // namespace cex
