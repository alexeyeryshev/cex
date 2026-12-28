// Gets one file from the internet into a folder, and checks it. The work runs in the background.
//
//     FileDownload job({ .url = url, .file = "a.gguf", .folder = folder, .sha256 = sum, .bytes = size },
//                      [this](Download::Phase phase, uint64_t bytes) { ... }, [this](Result<> r) { ... });
//
// The destructor cancels the job, and then no function runs. The part that is here stays in "a.gguf.partial", and the next
// job continues it. The file gets its name only with the right size and checksum.
#pragma once
#include "../base/core.hpp"

namespace cex {

// What the user sees of a download.
struct Download {
    std::string id;  // Of the offer.
    uint64_t    done = 0, total = 0;
    enum class Phase : uint8_t { running, checking, unpacking, failed, waiting } phase = Phase::running;  // waiting: for another program with the same folder.
    std::string error;
};
// "Downloading 42%", "Verifying…", "Installing…", "Waiting…".
std::string progress_label(const Download & d);

struct DownloadRequest {
    std::string url, file, folder;
    std::string sha256;
    uint64_t    bytes    = 0;
    bool        archive  = false;  // A ZIP file with the folder "cleanup-v3".
    bool        loopback = false;  // Also accept http://127.0.0.1, for tests.
};

class FileDownload : NoCopy {
  public:
    // Both functions run on the main thread. `progress` runs for each new phase and at most one time for each percent.
    FileDownload(DownloadRequest request, Fn<void(Download::Phase phase, uint64_t done)> progress, Fn<void(Result<>)> done);
    ~FileDownload();

  private:
    std::shared_ptr<struct DownloadJob> job_;
};

// The receipt of a file with the right checksum. It is also valid for Hex.
inline std::string receipt_path(const std::string & file) { return file + ".verified.json"; }

}  // namespace cex
