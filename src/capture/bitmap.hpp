// Pixels in memory, for the effects that Core Graphics does not have.
//
//     Bitmap b = Bitmap::draw(400, 300, [&](ui::Canvas & c) { c.image({ 0, 0, 400, 300 }, picture); });
//     blur(b, 14);
//     ui::Image soft = b.image();
#pragma once
#include "../ui/canvas.hpp"

namespace cex {

struct Bitmap {
    int                   w = 0, h = 0;
    std::vector<uint32_t> pixels;  // Row by row, as 0xAABBGGRR. The colors include the alpha.

    // One point of the canvas is one pixel.
    static Bitmap           draw(int w, int h, const Fn<void(ui::Canvas &)> & f);
    [[nodiscard]] ui::Image image() const { return ui::Image::from_rgba(pixels, w); }
};
constexpr uint32_t rgba(uint32_t rgb) { return 0xff000000 | (rgb & 0xff) << 16 | (rgb & 0xff00) | rgb >> 16; }

// What a blur finds outside of the bitmap: this color, or the nearest pixel if there is no color.
struct Outside {
    std::optional<uint32_t> left, top, right, bottom;
};
void blur(Bitmap & b, float sigma, const Outside & outside = {});  // Nearly a Gaussian blur.
void pixelate(Bitmap & b, float block);
// Pixels that look like blurred words, but tell nothing about the picture.
void fake_text(Bitmap & b, float sigma, float scale);

}  // namespace cex
