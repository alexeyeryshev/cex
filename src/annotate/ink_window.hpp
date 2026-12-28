// The screen while the user annotates it: the ink, the laser pointer, and at the start a red light at the edges.
//
//     Pen       pen(screen.frame.size(), held_modifiers());
//     InkWindow window(pen, { .area = screen.frame }, [&] { return now_ms() - start; });
//     s = window.changed.connect([&] { island.show_pen(pen.mode()); });
//     pen.handle(event, now), window.refresh();                            // After each change of the pen.
//
// While the pen button is on, the window takes the mouse. Without it, all clicks go to the apps below. While the pen draws,
// the window asks for the pointer and the modifiers in each frame. The destructor lets the ink fade away.
#pragma once
#include "../base/signal.hpp"
#include "../ui/window.hpp"
#include "ink.hpp"

namespace cex::annotate {

class InkWindow : NoCopy {
  public:
    struct Options {
        ui::Rect area;              // On the screen.
        bool     in_movie = false;  // For a normal recording: the movie shows the ink.
    };
    InkWindow(Pen & pen, const Options & options, Fn<int64_t()> now);
    ~InkWindow();
    void refresh();

    Signal<> changed;  // The mode of the pen.

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// The drawing tools of a normal recording:
//
//     hooks.open_drawing  = [&](const RecordingTarget & t, Fn<void()> closed) { return ink.open(t.area, std::move(closed)); };
//     hooks.close_drawing = [&] { ink.close(); };
class RecordingInk : NoCopy {
  public:
    bool open(ui::Rect area, Fn<void()> closed);  // Without an area: the screen with the pointer. `closed`: the user pressed Escape.
    void close() { user_.stop(), window_.reset(), pen_.reset(); }

  private:
    std::optional<Pen>         pen_;
    std::shared_ptr<InkWindow> window_;
    Subscription               user_;
    Fn<void()>                 closed_;
};

}  // namespace cex::annotate
