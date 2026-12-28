// Pictures that stay above all other windows. The user moves them, zooms them, and closes them.
//
//     pins.copy = [&](const std::string & path, const ui::Image & picture) { ... };  // The file can be gone.
//     pins.open(path);
#pragma once
#include "../base/async.hpp"
#include "../ui/window.hpp"

namespace cex {

// The size of a new pin on a screen with this free area, and the nearest zoom that a pin of this size accepts.
ui::Size pin_size(ui::Size pixels, float screen_scale, ui::Rect visible);
float    pin_zoom(ui::Size size, float zoom);

enum class PinAction : uint8_t { close, close_all, reset, copy, reveal };

// One picture, without its window.
class PinView : NoCopy {
  public:
    explicit PinView(ui::Image p) : picture_(std::move(p)) {}
    void draw(ui::Ui & ui);
    [[nodiscard]] const ui::Image & picture() const { return picture_; }

    Fn<void(PinAction)> action;
    Fn<void(float)>     zoom;  // Gets a factor.

  private:
    ui::Image picture_;
    Alive     alive_;
};

class Pins : NoCopy {
  public:
    explicit Pins(bool windows = true) : windows_(windows) {}
    ~Pins();
    void open(const std::string & path);  // Reads the file on a worker thread. A 13th pin closes the first one.
    void close_all();
    [[nodiscard]] size_t count() const { return pins_.size(); }

    Fn<void(const std::string & path, const ui::Image & picture)> copy;
    Fn<void(const std::string & path)>                            reveal;

  private:
    struct Pin;
    Task<> load(std::string path);
    void   act(Pin & pin, PinAction a);
    void   zoom(Pin & pin, float to);
    void   close(size_t index);

    bool                              windows_;
    std::vector<std::shared_ptr<Pin>> pins_;  // Oldest first.
    Alive                             alive_;
};

}  // namespace cex
