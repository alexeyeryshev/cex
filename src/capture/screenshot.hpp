// Takes pictures of the screens with ScreenCaptureKit, and reads text in them with Vision. Neither runs before the first call.
//
//     auto picture = co_await take_picture({ .display = 1, .area = { 100, 100, 640, 400 } }, false);
//     if (picture) data = encode(*picture, ImageFormat::png, 90);
#pragma once
#include "../base/async.hpp"
#include "../store/settings.hpp"
#include "../ui/canvas.hpp"

namespace cex {

// One window, or an area of a screen, or a full screen if the area is empty. Areas are in screen points, see ui::Screen.
struct ShotTarget {
    uint32_t display = 0, window = 0;
    ui::Rect area;
};
struct Picture {
    ui::Image image;
    float     scale = 2;  // Pixels for each point.
};
// Without the windows of this app. With `scale_1x`, one pixel is one point.
Task<Result<Picture>> take_picture(ShotTarget target, bool scale_1x);

// The screens at one moment. The user selects an area on this picture, so a menu stays open in the screenshot.
struct FrozenScreen {
    uint32_t  display = 0;
    ui::Rect  frame;  // In screen points.
    ui::Image image;
};
Task<std::vector<FrozenScreen>> freeze_screens();
Result<Picture>                 crop(std::span<const FrozenScreen> screens, const ShotTarget & target, bool scale_1x);

Result<std::string>       encode(const Picture & picture, ImageFormat format, int quality = 90);
// A picture that the user or another program names. Not a link, at most 256 MB, and at most 16384 pixels on a side.
Result<ui::Image>         load_picture(const std::string & path);
Task<Result<std::string>> read_text(ui::Image image);  // One line for each line in the picture.

struct OpenWindow {
    uint32_t    id = 0;
    std::string title;
    ui::Rect    frame;
};
std::vector<OpenWindow> open_windows();  // On the screens now, from front to back, without the windows of this app.

}  // namespace cex
