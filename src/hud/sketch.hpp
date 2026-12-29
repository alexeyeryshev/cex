// A picture of the HUD as a list of shapes. `Renderer` draws it with Metal.
//
//   Sketch s;
//   s.glow({ 60, 40 }, 30, 12, fade(kPearl, 0.2f), 0.5f);
//   s.text({ 10, 10, 90, 28 }, "hello", { .size = 15 }, kPearlCore);
//   ui::Image image = renderer.picture(s, { 120, 80 }, 2);
#pragma once
#include <array>
#include <string>
#include <vector>

#include "../ui/canvas.hpp"

namespace cex::hud {

using ui::Point, ui::Rect, ui::Size;

// A color in linear light, where 0.5 is half of the light. Only in this form do glows add like real light.
struct Ink {
    float r = 0, g = 0, b = 0, a = 0;
};
constexpr Ink ink(ui::Color c) {
    // From sRGB: x^2.4 is x² · ⁵√x². libc++ has no constexpr `pow` yet, so Newton's method finds the root.
    constexpr auto linear = [](float v) {
        if (v <= 0.04045f) return v / 12.92f;
        const float x = (v + 0.055f) / 1.055f, y = x * x;
        float       root = 1;
        for (int i = 0; i < 12; ++i) root = (4 * root + y / (root * root * root * root)) / 5;
        return y * root;
    };
    return { linear(c.r), linear(c.g), linear(c.b), c.a };
}
constexpr Ink ink(uint32_t hex, float alpha = 1) { return ink(ui::rgb(hex, alpha)); }
constexpr Ink mix(Ink a, Ink b, float t) { return { std::lerp(a.r, b.r, t), std::lerp(a.g, b.g, t), std::lerp(a.b, b.b, t), std::lerp(a.a, b.a, t) }; }
constexpr Ink fade(Ink c, float alpha) { return { c.r, c.g, c.b, c.a * alpha }; }

inline constexpr Ink kSmoke = ink(0x111114, 0.94f), kPearl = ink(0xdbd4c4), kPearlCore = ink(0xfaf5eb), kCoralCore = ink(0xffa899), kLabel = ink(0xf0f0f0);

// One shape for the graphics card. `resources/hud.metal` has the same layout. Colors are multiplied by their alpha.
struct Shape {
    enum class Kind : uint32_t { pill, glow, gradient, glass, curve, rim, edge, island, buttons, text, word, plate };
    Rect                 rect, clip;
    Ink                  fill, line;
    std::array<float, 4> a{}, b{};
    Kind                 kind  = Kind::pill;
    float                alpha = 1;
    uint32_t             rim   = 0;
    int32_t              label = -1;
};
static_assert(sizeof(Shape) == 112);

struct Outline {
    Ink   ink;
    float width = 0;
};
struct Shade {
    float blur = 0, dy = 0, alpha = 0;
};
// A plate that looks like dark glass, for macOS versions without native glass and for pictures.
struct GlassLook {
    Ink   rim;
    float width = 0.55f, spread = 4.5f, glow = 0.03f, prism = 0.06f, wash = 0.015f;
};
// The light on the edge of a pill.
struct RimGlow {
    float angle = 0;             // Where the light is on its way around the pill. 0 is its home: the right end of the Live Words pill, where the
    float dock  = 0;             // words come in, or the left end of an island. 1: it stays at home.
    float voice = 0, onset = 0;  // The voice, and the start of each syllable.
    bool  operator==(const RimGlow &) const = default;
};
// The light on the edge of a glass island. Clear glass shows where the colors are weak.
struct IslandGlow {
    RimGlow light;                          // Of the red light.
    float   red = 0, amber = 0, green = 0;  // The strength of each color.
    bool    operator==(const IslandGlow &) const = default;
};
// The light on the two buttons at the ends of the pill.
struct ButtonGlow {
    float open = 0, left = 0, right = 0, tilt = 0;
};
// The ends of the pill bend a word like a thick lens.
struct Lens {
    Rect  pill;
    float left = 0, right = 0;  // The strength of each end. A word at rest has no lens.
    float wing = 0;             // How far the buttons are open, 0 to 1.
};
// Text, an SF Symbol, or an image file. The renderer keeps its picture for some frames after the last use.
struct Label {
    enum class Kind : uint8_t { text, symbol, file };
    std::string text;  // Or the name of the symbol, or the path.
    ui::Font    font;
    Size        size;
    ui::Align   align = ui::Align::left;
    Kind        kind  = Kind::text;
    bool        operator==(const Label &) const = default;
};

class Sketch {
  public:
    void clear() { shapes.clear(), labels.clear(), clip = kEverywhere, alpha = 1; }

    void pill(Rect r, Ink fill, const Outline & outline = {}, const Shade & shade = {});  // The ends are round.
    void disc(Point center, float radius, Ink fill) { pill({ center.x - radius, center.y - radius, 2 * radius, 2 * radius }, fill); }
    void glow(Point center, float rx, float ry, Ink light, float softness);
    void gradient(Rect r, Ink top, Ink bottom);
    void glass(Rect r, Ink fill, const GlassLook & look);
    void curve(Point from, Point control, Point to, float half_width, Ink light);
    void rim(Rect r, Rim material, const RimGlow & glow, const ButtonGlow & buttons);
    void edge(Rect r, float voice);  // The quiet edge of the waveform pill on native glass.
    void island(Rect r, float radius, const IslandGlow & glow);
    void buttons(Rect r, const ButtonGlow & glow);
    void text(Rect box, std::string text, const ui::Font & font, Ink ink, ui::Align align = ui::Align::left);
    void word(Rect box, std::string text, const ui::Font & font, Ink ink, const Lens & lens);
    void symbol(Rect box, std::string name, float size, Ink ink);
    // An app icon as a thick plate, `side` points wide in the middle of `r`, with its shadow and its reflection on the floor. `turn` tilts it to the
    // right and down.
    void plate(Rect r, std::string file, float side, Point turn);

    static constexpr Rect kEverywhere{ -1e4f, -1e4f, 2e4f, 2e4f };
    Rect                  clip  = kEverywhere;  // The next shapes show only here,
    float                 alpha = 1;            // and with this strength.
    std::vector<Shape>    shapes;
    std::vector<Label>    labels;

  private:
    Shape & add(Shape::Kind kind, Rect r, Ink fill = {}, Ink line = {});
    Shape & add(Shape::Kind kind, Label label, Rect r, Ink ink);
};

}  // namespace cex::hud
