// Draws a document of the screenshot editor. The window and the finished file use the same code, so they look the same.
//
//     Painter painter(picture, 2);
//     painter.draw(canvas, drawing.now(), drawing.area(), { 10, 58, 940, 572 });
//     data = encode({ painter.flatten(drawing.now()), 2 }, ImageFormat::png);
#pragma once
#include "bitmap.hpp"
#include "drawing.hpp"

namespace cex::shot {

void add_shape(ui::Path & p, Shape shape, Rect r, float scale);

class Painter : NoCopy {
  public:
    Painter(ui::Image picture, float scale) : picture_(std::move(picture)), scale_(scale) {}

    // Draws a part of the picture, in pixels, into an area of the canvas, and the backdrop around this area. `draft` is
    // above all marks, and `hidden` is the index of a mark that the user edits in a text field now.
    void draw(ui::Canvas & c, const State & s, Rect part, Rect to, const Mark * draft = nullptr, int hidden = -1);
    // The space that the backdrop needs on each side, in pixels.
    static float margin(const State & s, Rect part);
    // The picture with its marks, its crop, and its backdrop, in full resolution.
    ui::Image flatten(const State & s);
    [[nodiscard]] const ui::Image & picture() const { return picture_; }

    // One mark. One point of the canvas is one pixel of the picture. A `redact` mark needs the picture under it.
    static void draw_mark(ui::Canvas & c, const Mark & m, float scale, int dim, Size picture);

  private:
    // The pixels that hide an area. `below` are the marks under it, because their pixels go in too.
    struct Patch {
        std::shared_ptr<const Mark>              mark;
        std::vector<std::shared_ptr<const Mark>> below;
        int                                      dim = 0;
        Rect                                     area;
        ui::Image                                image;
    };
    void          ground(ui::Canvas & c, int backdrop, Rect part, Rect to);  // Everything under the marks.
    void          marks(ui::Canvas & c, const State & s, size_t count, int hidden = -1);
    const Patch & patch(const State & s, size_t index, int hidden);
    [[nodiscard]] Rect visible(const Mark & m) const;  // The whole pixels of the picture under a mark.
    Patch         make_patch(const State & s, const Mark & m, size_t below, int hidden = -1);

    ui::Image          picture_, small_;  // `small_` is the ground in the size of the window.
    Rect               small_part_;
    Size               small_size_;
    int                small_backdrop_ = 0;
    float              scale_;
    std::vector<Patch> patches_;
};

}  // namespace cex::shot
