// The ZIP files of updates. A ZIP file lists its files two times, and two programs can read two different lists. This reader
// accepts only an archive where both lists agree and leave no gap, and only names and links that stay in the bundle.
//
//     const auto files = read_archive(bytes, "Cex.app");               // No I/O. The files point into `bytes`.
//     if (files) (void)unpack(*files, "/an/empty/private/folder");     // Checks the size and the checksum of each file.
#pragma once
#include "release.hpp"

#include <span>

namespace cex::release {

struct ArchiveFile {
    enum Kind : uint8_t { file, folder, link } kind = file;
    std::string      path;                    // "Cex.app/Contents/Info.plist"
    std::string_view data;                    // As it is in the archive. For a link: its target.
    bool             packed = false, executable = false;
    uint32_t         size = 0, checksum = 0;  // After the unpacking.
};
Checked<std::vector<ArchiveFile>> read_archive(std::string_view bytes, std::string_view bundle);
Checked<>                         unpack(std::span<const ArchiveFile> files, const std::string & folder);

}  // namespace cex::release
