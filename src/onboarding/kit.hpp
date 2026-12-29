// The drawing kit of the first-run guide: its colors, its type, and a pen that draws text, boxes with light and shadow, keys, and buttons.
//
//     Pen p(ui, pictures, look(ui.theme().dark, ui.theme().skin), ui::reduce_motion());
//     auto group = p.pose({ .scale = 0.98f, .alpha = 0.5f }, { 490, 380 });  // Until the end of the scope.
//     p.say({ 20, 60 }, "Cex is ready", p.c.title, p.c.text);
//     if (p.button({ 20, 100 }, "Continue", { Kind::contrast })) flow.next();
#pragma once
#include "../ui/ui.hpp"
#include "motion.hpp"

#include <map>
#include <span>

namespace cex::guide {

using ui::Align, ui::Color, ui::Point, ui::Rect, ui::Size;

// A style of text: the font, and the height of a line.
struct Type {
    ui::Font font;
    float    line;
};
namespace type {
constexpr Type make(float size, float line, float weight, float tracking = 0, bool digits = false) {
    return { { .size = size, .digits = digits, .inter = weight, .tracking = tracking }, line };
}
inline constexpr Type lead = make(15, 22, 410), body = make(14, 21, 400), ui = make(13, 20, 440, -.04f), strong = make(13, 20, 530, -.04f), field = make(13, 18, 440);
inline constexpr Type meta = make(13, 18, 420, 0, true), percent = make(13, 18, 520, 0, true), note = make(12, 16, 440), clock = make(12, 16, 450, 0, true);
inline constexpr Type small = make(11, 12, 440, .05f), small_digits = make(11, 12, 440, .05f, true), small_strong = make(11, 12, 530, .05f), sender = make(11, 13, 650);
inline constexpr Type stamp = make(12, 16, 650), tally = make(14, 18, 640, 0, true), sign = make(22, 30, 520), mark = make(19, 22, 760.9f), tile = make(17, 22, 620, 0, true);
inline constexpr Type call = make(30, 34, 955.2f, -.5f), score = make(76, 78, 724.4f, -2, true), fly = make(32, 36, 640), fly_heavy = make(32, 36, 700);
inline constexpr Type key_word = make(8.2f, 10, 470), key_letter = make(12, 14, 490), key_lit = make(12, 14, 600), cap = make(11, 14, 400);
}  // namespace type
float width(std::string_view text, const Type & t);
// Breaks a text at spaces. The last word does not stand alone if the word before it can come with it.
std::vector<std::string_view> wrap(std::string_view text, const Type & t, float width);

// `mix` mixes the values of two colors, and `blend` mixes their light.
float light_of(float value);
float value_of(float light);
Color blend(Color a, Color b, float t);
// The canvas mixes the values of colors, but a fade looks even when the light changes evenly: on black, half of the light is 73 % of the value. These
// two tell how much of the values of an ink looks like a part of its light on a surface, and the other way.
float cover_like(Color on, Color ink, float light);
float light_like(Color on, Color ink, float cover);

struct Hue {
    Color fill, ink, pure;
};
enum class Tint : uint8_t { cobalt, lilac, amber, mint, coral, blue, yuzu };

struct Look {
    bool  dark;
    Color base, page, layer1, layer2, layer3, layer4, contrast, raised, line;
    Color text, muted, faint, strong, icon;
    Color accent, focus, ember, ember_top, ember_high, ember_low;
    Color on_accent = ui::kWhite, on_contrast = ui::kWhite;  // Text and symbols there.
    Color ok, ok_back, ok_line, warning, warning_back, danger, danger_back, danger_line, bubble, bubble_line;
    Type  title, name;
    bool  holy = false;  // The titles are gold, and so is the light of a key.

    [[nodiscard]] Hue   hue(Tint t) const;
    [[nodiscard]] Color line_on(Color back, float alpha) const { return mix(back, dark ? ui::kWhite : ui::kBlack, alpha); }  // Hairlines, and the light under the pointer.
    // The glow of a hot word, from embers at 0 to nearly white at 1.
    [[nodiscard]] Color glow(float heat) const;
};
const Look & look(bool dark, Skin skin = Skin::standard);

// Where a thrown thing is after `t` seconds. The air slows it, and it falls.
inline Point thrown(Point from, Point speed, float t, float drag, float gravity) {
    const float reach = (1 - std::exp(-drag * t)) / drag, fall = gravity / drag;
    return { from.x + speed.x * reach, from.y + fall * t + (speed.y - fall) * reach };
}

enum class Icon : uint8_t { none, arrow, check, microphone, cursor, keyboard, lock };
enum class Lift : uint8_t { neutral, contrast, raised, floating };
enum class Kind : uint8_t { contrast, neutral, plain, quiet, faint };  // From the loud action of a page to the quiet ones.
struct ButtonLook {
    Kind  kind = Kind::neutral;
    float arrow = 0, height = 28, pad = 11, radius = 6;
    Type  font = type::strong;
    float gap  = 6;  // Before the arrow.
    Icon  icon = Icon::none;  // Before the text.
};
float width(std::string_view label, const ButtonLook & b);

// Pictures of what is slow to draw: shadows, and keys in a tray. Each one stays as long as every frame uses it.
class Pictures : NoCopy {
  public:
    using Key = std::vector<float>;  // All numbers that make a picture what it is.
    struct Part {
        Point     at;  // In pixels.
        ui::Image image;
    };
    // `make` gives the parts of the picture if they are not here.
    const std::vector<Part> & get(const Key & key, const Fn<std::vector<Part>()> & make);
    void end_frame();  // Drops the pictures that the last frame did not use.

  private:
    struct Entry {
        std::vector<Part> parts;
        bool              used = true;
    };
    std::map<Key, Entry> made_;
};
// A blur around a surface. `dy` moves it down, and `strength` is its alpha at the surface.
struct Drop {
    float dy, blur, strength;
};

class Pen : NoCopy {
  public:
    Pen(ui::Ui & u, Pictures & pictures, const Look & l, bool no_motion) : ui(u), c(l), still(no_motion), pictures_(pictures) {}

    ui::Ui &     ui;
    const Look & c;
    const bool   still;        // The user reduced the motion: things fade in their place.
    bool         live = true;  // Controls work. A page that leaves has none.

    struct Group;
    Group pose(const Pose & q, Point about = {});
    // The colors come closer to `on`, as if the group was transparent. Shapes that overlap still hide each other.
    Group dim(Color on, float alpha);

    // Text starts at the top of its line, and ends with "…" if it needs more than `room`. `say` also tells VoiceOver.
    void text(Point at, std::string_view s, const Type & t, Color ink, Align align = Align::left, float room = 2000);
    void say(Point at, std::string_view s, const Type & t, Color ink, Align align = Align::left, ui::Here here = {});
    void title(Point at, std::string_view s, Align align = Align::left, ui::Here here = {});
    void icon(Icon icon, Point at, float size, Color ink);
    void image(Rect r, const ui::Image & image, float radius) { ui.canvas().image(r, image, radius, ui::Fit::fill, now_.cover * now_.tone); }
    // The same rectangle with its edges on whole pixels, so that surfaces beside each other have no seam.
    [[nodiscard]] Rect snapped(Rect r) const;
    // A picture with the resolution of the screen. `light` adds it to the page, and on a light page it is ink on white paper.
    void pixels(Point at, const ui::Image & picture, bool light = false);

    void fill(Rect r, Color ink, float radius = 0) { ui.canvas().fill(r, toned(ink), radius); }
    void fill(const ui::Path & path, Color ink) { ui.canvas().fill(path, toned(ink)); }
    void stroke(const ui::Path & path, Color ink, float width) { ui.canvas().stroke(path, toned(ink), { .width = width }); }
    void border(Rect r, float radius, Color ink, float width) { ui.canvas().border(r, { toned(ink), width }, radius); }
    void line(Point a, Point b, Color ink, float width) { ui.canvas().line(a, b, toned(ink), { .width = width }); }
    void shade(Rect r, Color top, Color bottom, float radius) { ui.canvas().fill(r, ui::Gradient{ toned(top), toned(bottom) }, radius); }
    void box(Rect r, float radius, Color ink, Color line, float width = 0.5f) { ui.canvas().box(r, toned(ink), { toned(line), width }, radius); }
    void dot(Point at, float radius, Color ink) { fill({ at.x - radius, at.y - radius, 2 * radius, 2 * radius }, ink, radius); }
    // The light or the shadow around a surface, but not below it. `alpha` can change in each frame, and the other numbers should stay.
    void cast(Rect surface, float radius, std::initializer_list<Drop> drops, Color ink, float alpha = 1);
    void lift(Rect r, float radius, Lift lift, Color on);  // The light and the shadows around a surface. Draw the surface after it.
    void sheet(Rect r, float radius);                      // A card that floats over the page.
    [[nodiscard]] Color sheet() const { return c.dark ? c.raised : c.base; }
    void flash(Rect r, float radius, Color ink, float alpha);  // Light over a whole sheet and its letters.

    ui::Touch touch(Rect r, const ui::TouchOptions & o = {}, ui::Here here = {});
    bool      button(Point at, std::string_view label, const ButtonLook & b, std::optional<Color> on = {}, ui::Here here = {});  // `on` is the color behind it.
    void      radio(Point at, bool on);
    void      badge(Point right, std::string_view label);
    static float tray_width(std::span<const std::string> keys);
    void         tray(Point at, std::span<const std::string> keys, float press);
    // A sentence with the keys of the shortcut in it. `middle` is the center of the line.
    void         keys_line(Point middle, std::string_view before, std::span<const std::string> keys, std::string_view after, float press = 0);
    void         meter(Point at, float size, float progress);  // The outline of a hexagon that fills clockwise.
    void         logo(Point middle, float size, float age);

    [[nodiscard]] float scale() const { return now_.scale; }
    [[nodiscard]] Point placed(Point p) const { return { p.x * now_.scale + now_.move.x, p.y * now_.scale + now_.move.y }; }  // In the window.

  private:
    struct State {
        float scale = 1, alpha = 1, tone = 1;
        float cover = 1;  // The alpha of the canvas: `alpha` for the ink that needs the most.
        Point move;
        Color on;
    };
    [[nodiscard]] Color toned(Color ink) const;
    void                tell(Point at, std::string_view s, const Type & t, Align align, ui::Here here);  // VoiceOver.

    Pictures & pictures_;
    State      now_;
};
// The changes of a group last until the end of its scope.
struct [[nodiscard]] Pen::Group : NoCopy {
    Group(Pen & p, const State & next);
    ~Group();

  private:
    Pen &          pen_;
    const State    before_;
    const ui::Rect area_;
};

}  // namespace cex::guide
