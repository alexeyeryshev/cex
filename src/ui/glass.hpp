// The look of everything that floats above other windows: toolbars, popovers, and round buttons on a picture. macOS 26
// draws the glass itself, older systems get a blur, and a picture of a view shows a plain sheet.
//
//     ui.glass({ 10, 10, 74, 38 }, { .radius = 19 }, [&] {
//         if (glass::icon(ui, { 15, 15, 28, 28 }, "pin", "Pin to Screen")) pin();
//     });
#pragma once
#include "ui.hpp"

namespace cex::ui::glass {

inline constexpr Color kSmoke = rgb(0x0a0a10), kPaper = rgb(0xf7f7fa), kRed = rgb(0xff453a), kGreen = rgb(0x30d158), kAmber = rgb(0xffd60a), kBlue = rgb(0x0a84ff);
inline constexpr Color kNight = rgb(0x101014), kTick = rgb(0x4fe07a);              // The ink on a light button, and a green check mark.
inline constexpr float kInk = 0.96f, kInk2 = 0.76f, kInk3 = 0.38f, kHair = 0.12f;  // The strength of text, quiet text, hints, and lines.
inline constexpr float kPillHeight = 44, kButton = 32, kPopRadius = 16, kPopPad = 6, kRowRadius = 10;
// On glass, the capital letters are in the middle of a control, beside its symbol.
inline constexpr Font kBody{ .size = 13, .weight = Weight::medium, .caps = true }, kLead{ .size = 13, .caps = true }, kStrong{ .size = 13, .weight = Weight::semibold, .caps = true },
    kClock{ .size = 13, .weight = Weight::medium, .digits = true, .caps = true }, kSmall{ .size = 11.5f, .caps = true }, kHead{ .size = 11, .weight = Weight::semibold, .caps = true },
    kBadge{ .size = 11.5f, .weight = Weight::medium, .digits = true, .caps = true };

// The space for a text on a control. A whole number, so that all controls after it stay sharp.
inline float width(std::string_view text, const Font & font = kBody) { return std::ceil(text_width(text, font)); }
// White on dark glass, black on light glass.
constexpr Color ink(bool dark, float strength) { return dark ? gray(255, strength) : gray(0, strength * 0.92f); }

enum class Fill : uint8_t {
    quiet, soft, solid, stop,  // Nothing until the pointer comes; a light fill; the main button; red.
    chip, primary, crimson,    // The last three on a glass island. A chip that is on is almost white, with dark ink.
};
struct ControlOptions {
    Fill             fill    = Fill::quiet;
    bool             on      = false, enabled = true;
    bool             low     = false;  // For a button that waits, such as a close button.
    bool             bare    = false;  // Without a fill.
    float            radius  = -1;     // The default is a pill.
    std::string_view tooltip = {};
    bool             dark    = true;
    std::optional<Rect> reach = {};    // A larger area for the pointer.
};
// A control on glass. Draws its fill. `ink` is the color for its symbol and its text, and `rect` becomes smaller during a press.
struct Control {
    bool  clicked = false;
    Color ink;
    Rect  rect;
    Touch touch;
};
Control control(Ui & ui, Rect r, std::string_view label, const ControlOptions & o = {}, Here here = {});
bool    icon(Ui & ui, Rect r, std::string_view symbol, std::string_view label, const ControlOptions & o = {}, float size = 13.5f, Weight weight = Weight::medium, Here here = {});
// A round button on a picture, where there is no glass.
bool puck(Ui & ui, Point center, float side, std::string_view symbol, std::string_view label, float size = 11, bool danger = false, float reach = 0, Here here = {});
// The green switch in a row. It only draws, because the full row takes the click.
void green_switch(Ui & ui, Rect r, bool on, bool dark = true, Here here = {});
// True after a change.
bool slider(Ui & ui, Rect r, float & value, float min, float max, std::string_view label, float knob = 14, bool dark = true, Here here = {});

void symbol(Canvas & c, Rect box, std::string_view name, float size, Color color, Weight weight = Weight::medium);
inline void symbol(Canvas & c, Point center, std::string_view name, float size, Color color, Weight weight = Weight::medium) {  // Has room for each size.
    const float half = std::ceil(2 * size);
    symbol(c, Rect{ center.x - half, center.y - half, 2 * half, 2 * half }, name, size, color, weight);
}
void tick(Canvas & c, Point center, float size, float part, Color color);  // A check mark that writes itself. `part` is from 0 to 1.
void badge(Canvas & c, Point center, float part, bool still);              // The same on a green circle that lands.
void ring(Canvas & c, Point center, float radius, float width, float left, float ink = 0.92f, float track = 0.18f);  // The time that is left, from 1 to 0.
void tail(Canvas & c, Rect box, std::string_view text, const Font & font, Color color);  // Text that fades out at the end of the box.
void handle(Canvas & c, Point p, float side = 9);              // A white dot to pull a corner.
void plate(Canvas & c, Rect r, float radius);                  // Dark, for labels that move with the pointer.
void sheet(Canvas & c, Rect r, float radius, bool dark);       // The stand-in for glass in a picture.
void seam(Canvas & c, float x, float mid, float height, Color color);  // Between two groups of controls.

}  // namespace cex::ui::glass
