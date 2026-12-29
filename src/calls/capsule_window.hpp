// The capsule of a meeting on the screen, 12 points from a corner. The user can pull it with the pointer and throw it to another corner.
//
//     CapsuleWindow capsule(settings, calls, meetings);
//
// The window exists only while `calls.capsule()` is not empty. It never takes the keyboard, and it does not show in recordings of the screen. The
// glass is dark in the light theme too.
#pragma once
#include "../ui/window.hpp"
#include "calls.hpp"

namespace cex {

// Where the pill is: in its corner, under the pointer that pulls it, or on the way to the next corner. Times are in seconds.
class CapsulePlace {
  public:
    Corner     corner = Corner::top_left;
    ui::Screen screen;

    [[nodiscard]] ui::Rect pill(ui::Size size) const;
    void                   pull(ui::Point way, double time);  // `way` starts at the press of the button.
    // The pill slides on like a page that scrolls. It goes to the corner that is nearest to the end of this way.
    void drop(ui::Size size, std::span<const ui::Screen> screens, double time, bool still);
    bool step(float dt);  // False: the pill is in its corner.

  private:
    struct Moment {
        double    time = 0;
        ui::Point way;
    };
    [[nodiscard]] ui::Point speed(double time) const;

    std::vector<Moment> moments_;  // Of the pull.
    ui::Point           start_;
    hud::Glide          x_, y_;    // The distance from the corner.
};

class CapsuleWindow : NoCopy {
  public:
    CapsuleWindow(SettingsStore & settings, Calls & calls, Meetings & meetings);

  private:
    void                   update();
    void                   draw(ui::Ui & ui);
    void                   place();  // Moves the window, or closes it.
    void                   pull(ui::Point distance);
    void                   drop();
    [[nodiscard]] ui::Rect frame() const;

    SettingsStore &             settings_;
    Calls &                     calls_;
    Capsule                     capsule_;
    CapsulePlace                place_;
    ui::Size                    room_;    // The window has room for a capsule of this size.
    std::optional<ui::Point>    press_;   // On the screen, during a pull.
    double                      time_ = 0;
    int64_t                     second_ = 0;
    std::array<Subscription, 2> connections_;
    Alive                       alive_;
    std::unique_ptr<ui::Window> window_;
};

}  // namespace cex
