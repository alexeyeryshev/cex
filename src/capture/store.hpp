// The files of the captures: their folders, their names, and the list of them.
//
//     CaptureStore store(settings);
//     auto path = store.new_file(CaptureKind::screenshot, "png");  // ".../screenshots/Cex Screenshot 2026-12-28 at 14.03.22.png"
//     for (const Capture & c : store.list()) ...
//
// The recording module uses `new_file(CaptureKind::recording, "mp4")`, or `temporary_recording()` if the user does not save.
#pragma once
#include "../base/clock.hpp"
#include "../store/settings.hpp"

namespace cex {

enum class CaptureKind : uint8_t { screenshot, recording, annotation };
template <> inline constexpr auto kNames<CaptureKind> = names<CaptureKind>({
    { CaptureKind::screenshot, "screenshot" }, { CaptureKind::recording, "recording" }, { CaptureKind::annotation, "annotation" } });

struct Capture {
    CaptureKind kind = CaptureKind::screenshot;
    std::string path, title;         // The title is the file name without its extension, or the words of an annotation.
    std::string detail;              // "2 KB", or for an annotation its duration or its destination.
    int64_t     size = 0, modified_ms = 0;
    bool        operator==(const Capture &) const = default;
};

class CaptureStore : NoCopy {
  public:
    explicit CaptureStore(const SettingsStore & settings) : settings_(settings) {}

    [[nodiscard]] std::string root() const;  // The folder in the settings, or the data folder of the app.
    [[nodiscard]] std::string folder(CaptureKind kind) const;
    // A path that no file has. Makes the folder.
    [[nodiscard]] Result<std::string> new_file(CaptureKind kind, std::string_view extension, int64_t time_ms = now_ms()) const;
    // A file that nobody keeps. Deletes the temporary recordings of the days before.
    [[nodiscard]] Result<std::string> temporary_recording() const;

    // The screenshots and the recordings, newest first. Reads the folders again only after a file came or went.
    const std::vector<Capture> & list();
    void                         refresh() { list_key_.clear(); }  // A file changed its size.
    // Fails if the path is not a capture in one of our folders. Call this before the app deletes a file.
    [[nodiscard]] Result<> check_ours(std::string_view path) const;

  private:
    const SettingsStore & settings_;
    std::vector<Capture>  list_;
    std::string           list_key_;  // The folders and their times when we read them.
};

}  // namespace cex
