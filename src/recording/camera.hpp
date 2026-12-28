// The picture of the camera above all windows, for a recording. The user moves it, and the recording contains it.
//
//     CameraPicture camera;
//     if (!camera.show(CameraFrame::circle)) ...   // The user did not allow the camera. The first call asks.
//
// Main thread only. macOS ends an app that touches the camera without `NSCameraUsageDescription`, so this looks first.
#pragma once
#include "../base/async.hpp"
#include "../ui/geometry.hpp"

namespace cex {

enum class CameraFrame : uint8_t { circle, square, portrait };

struct CameraShape {
    ui::Size size;
    float    radius = 0;
};
CameraShape camera_shape(CameraFrame frame, float size = 180);  // `size` is from 64 to 600.

struct Camera {
    std::string id, name;
};
std::vector<Camera> cameras();  // Empty if the user denied the camera. This never asks.

class CameraPicture : NoCopy {
  public:
    CameraPicture();
    ~CameraPicture();
    [[nodiscard]] static bool available();  // The app has the text that macOS shows with its question.
    // Shows the picture, or changes its frame. An empty `camera` is the default camera.
    bool show(CameraFrame frame, const std::string & camera = {});
    void hide();
    [[nodiscard]] bool visible() const { return picture_ != nullptr; }

    Fn<void()> shown;  // The window is on the screen.
    Fn<void()> lost;   // The camera does not work, so the picture is gone.

  private:
    struct Picture;
    Task<>                   open(std::string camera);
    std::shared_ptr<Picture> picture_;
    bool                     asked_ = false;
    Alive                    alive_;
};

// The frame of a window that the pointer holds at the point `grab`. Its part `inner` stays on the screen.
ui::Rect dragged_frame(ui::Rect inner, ui::Size window, ui::Point grab, ui::Point pointer, ui::Rect screen, float edge = 0);

}  // namespace cex
