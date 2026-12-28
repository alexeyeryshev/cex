// The clipboard. Main thread only. $CEX_CLIPBOARD names another pasteboard, so a test never touches the clipboard of the user.
//
// A paste that brings the old clipboard back:
//   const auto before = Snapshot::take();
//   copy_transient(text, [&] { the target app took the text });
//   const auto ours = change_count();
//   ... send ⌘V and wait for the target app ...
//   if (change_count() == ours) before->restore();              // Not if the user copied something else.
#pragma once
#include "../base/async.hpp"

#include <span>

namespace cex::clipboard {

int64_t change_count();
// Empty if there is no text, if the text is long, or if the app that wrote it marked it as secret or temporary.
std::string text(size_t max_bytes = 16'384);
void        copy(std::string_view text);  // For text that the user copies.
// For text that is on the clipboard only until the paste. Clipboard managers ignore it, and other devices do not get it.
// `when_read` runs one time, when an app takes the text.
void copy_transient(std::string_view text, Fn<void()> when_read = {});
bool copy_file(const std::string & path, bool with_image = true);  // With the picture, for apps that do not take files.
bool copy_image(std::span<const uint8_t> png_or_jpeg);

// A copy of everything that is on the clipboard, in all formats. The app that owns the content writes some of them only when
// somebody asks, and it can be slow or hang. So another thread asks.
class Snapshot : NoCopy {
  public:
    static std::unique_ptr<Snapshot> take();  // Waits for 20 ms at most. Then the copy goes on in the background.
    ~Snapshot();
    // False if something is missing after this time: a file that an app only promises, more than 256 MB, or slow data.
    [[nodiscard]] Task<bool> complete(std::chrono::milliseconds limit = {}) const;
    void                     restore() const;  // Brings back what the copy has.

  private:
    struct Impl;
    explicit Snapshot(std::shared_ptr<Impl> impl);
    std::shared_ptr<Impl> impl_;
};

}  // namespace cex::clipboard
