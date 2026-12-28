// The pictures of a package: frames of the video with the ink and the numbers of the marks, and a contact sheet of them.
//
//     const Drawn drawn = co_await draw_stills({ .video = dir + "/recording.mp4", .folder = dir, .title = a.id, .stills = stills_of(a) }, stop);
//     drop_missing(a, [&](const Keyframe & k) { return std::ranges::contains(drawn.files, k.file); });
#pragma once
#include "../base/async.hpp"
#include "../ui/canvas.hpp"
#include "keyframes.hpp"

namespace cex::annotate {

inline constexpr std::string_view kContactSheet = "contact-sheet.png";

struct StillJob {
    std::string        video, folder, title;
    int64_t            video_offset_ms = 0;  // The capture time of the first frame.
    std::vector<Still> stills          = {};
};
struct Drawn {
    std::vector<std::string> files;  // Of the stills. A picture that fails is not in this list.
    bool                     sheet = false;
};
// Continues on the main thread. A stop gives the pictures that are ready.
Task<Drawn> draw_stills(StillJob job, std::stop_token stop);

// One still picture, not larger than 1920 pixels. For any thread.
ui::Image draw_still(const ui::Image & frame, const Still & still);
struct Cell {
    std::string label;
    ui::Image   image;
};
ui::Image draw_sheet(std::span<const Cell> cells, std::string_view title);

}  // namespace cex::annotate
