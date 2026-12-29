// Draws shapes, text, SF Symbols, and images with Core Graphics.
#pragma once
#include "geometry.hpp"
#include "theme.hpp"

#include <span>

struct CGContext;
struct CGImage;
struct CGPath;
#ifdef __OBJC__
@class NSFont;
#endif

namespace cex::ui {

enum class Weight : uint8_t { regular, medium, semibold, bold };
struct Font {
    float  size   = size::body;
    Weight weight = Weight::regular;
    bool   mono   = false;  // Fixed width.
    bool   digits = false;  // Digits of one width, for times and counters.
    bool   rounded = false;
    float  inter = 0;       // The weight of the font Inter, 400 to 960. 0 is the font of the system.
    bool   cinzel = false;  // The Roman capitals of the font Cinzel, bold.
    float  tracking = 0;    // More or less space after each letter.
    bool   caps  = false;   // The capital letters are in the vertical center of a box. The default is the full height of the letters.
    bool   operator==(const Font &) const = default;
};
enum class Align : uint8_t { left, center, right };

#ifdef __OBJC__
NSFont * native_font(const Font & font);
#endif

// The width of one line of text.
float text_width(std::string_view text, const Font & font);

// Text in several styles, or on several lines.
struct Span {
    std::string text;
    Font        font;
    Color       color;
    Color       fill   = kClear;  // A rounded background.
    bool        strike = false, underline = false;
};
class TextBlock {
  public:
    // Breaks the text at `width`. `max_lines` 0 means no limit. Text that does not fit ends with "…".
    TextBlock(std::vector<Span> spans, float width, float line_height = 0, int max_lines = 0, Align align = Align::left);
    TextBlock(std::string_view text, const Font & font, Color color, float width, float line_height = 0, int max_lines = 0, Align align = Align::left);
    [[nodiscard]] Size size() const;
    [[nodiscard]] int  lines() const;
    // The rectangles of a range of bytes in the joined text.
    [[nodiscard]] std::vector<Rect> boxes(size_t from, size_t to) const;

  private:
    friend class Canvas;
    struct Layout;
    std::shared_ptr<const Layout> layout_;
};

class Canvas;

// A bitmap. Copies share the pixels.
class Image {
  public:
    Image() = default;
    explicit Image(CGImage * image);  // Keeps a reference.
    // Reads a file. `max_pixels` limits the longer side and saves memory.
    static Image load(const std::string & path, int max_pixels = 0);
    static Image app_icon(const std::string & bundle_id_or_path, int pixels);
    static Image from_rgba(std::span<const uint32_t> pixels, int width);  // Row by row. The colors include the alpha.
    // A picture that `f` draws, with `scale` pixels for each point. Only the main thread can draw symbols and `text(Rect, ...)`.
    static Image draw(Size size, float scale, const Fn<void(Canvas &)> & f, bool opaque = false);
    explicit operator bool() const { return image_ != nullptr; }
    [[nodiscard]] CGImage * cg() const { return image_.get(); }
    [[nodiscard]] Size      pixels() const;

  private:
    std::shared_ptr<CGImage> image_;
};
enum class Fit : uint8_t { fill, contain, stretch, pixels };  // `pixels` stretches too, but each pixel stays a sharp square.

class Path {
  public:
    Path();
    Path & move(Point p);
    Path & line(Point p);
    Path & curve(Point c1, Point c2, Point p);
    Path & quad(Point c, Point p);
    Path & arc(Point center, float radius, float from, float to, bool clockwise = true);  // Radians. 0 points to the right.
    Path & rect(Rect r, float radius = 0);
    Path & ellipse(Rect r);
    Path & close();
    [[nodiscard]] CGPath * cg() const { return path_.get(); }

  private:
    std::shared_ptr<CGPath> path_;
};

struct Border {
    Color color;
    float width = 1;
};
struct Shadow {
    Color color;
    float blur = 0, dy = 0;
};
struct Gradient {
    Color top, bottom;
    bool  horizontal = false;
};
struct Stroke {
    float              width = 1;
    bool               round = true;
    std::vector<float> dash;
};

// A null context measures only: the drawing functions do nothing.
class Canvas : NoCopy {
  public:
    // The context of a view measures shadows in points, and a bitmap measures them in pixels.
    Canvas(CGContext * context, Rect dirty, float scale, bool in_window = false) : cg_(context), dirty_(dirty), scale_(scale), shadow_unit_(in_window ? 1 : scale) {}
    // Another unit for a part of a drawing: (0, 0) is at `origin`, and one unit is `k` points of `c`. `c` must wait until the end.
    Canvas(Canvas & c, Point origin, float k);

    // True if the canvas draws this area. Skip expensive work for hidden areas.
    [[nodiscard]] bool  shows(const Rect & r) const { return cg_ && dirty_.touches(r); }
    // True if this box with round corners covers all that the canvas draws.
    [[nodiscard]] bool  is_inside(const Rect & box, float radius) const { return cg_ && (box.inset(radius, 0).contains(dirty_) || box.inset(0, radius).contains(dirty_)); }
    [[nodiscard]] float scale() const { return scale_; }  // Pixels for each point.
    [[nodiscard]] CGContext * cg() const { return cg_; }
    // What the canvas draws, in its units. Change it together with the transformation of `cg()`.
    [[nodiscard]] Rect area() const { return dirty_; }
    void               set_area(Rect r) { dirty_ = r; }

    // Between these two calls, the canvas draws nothing.
    void pause() { paused_ = std::exchange(cg_, nullptr); }
    void resume() { cg_ = std::exchange(paused_, nullptr); }

    void fill(Rect r, Color c, float radius = 0);
    void fill(Rect r, const Gradient & g, float radius = 0);
    void border(Rect r, const Border & b, float radius = 0);  // Inside the edge.
    void box(Rect r, Color c, const Border & b, float radius, const Shadow & s = {});
    void line(Point a, Point b, Color c, const Stroke & s = {});
    void hairline(float x, float y, float width, Color c) { fill({ x, y - 0.5f, width, 0.5f }, c); }
    void dim(Rect r, Rect hole, float part);  // Takes this part of the light away, but not in the hole.
    void fill(const Path & p, Color c, bool even_odd = false);
    void fill(const Path & p, const Gradient & g);
    void stroke(const Path & p, Color c, const Stroke & s = {});

    // One line, in the vertical center of the box. Text that does not fit ends with "…".
    void text(Rect box, std::string_view s, const Font & f, Color c, Align align = Align::left);
    void text(Rect box, std::string_view s, const Font & f, const Gradient & g, Align align = Align::left);  // From the top of the letters to their baseline.
    void text(Point at, const TextBlock & block);
    // An SF Symbol in the center of the box. `size` is the size of the text next to it. A symbol that is too large shrinks.
    // `plain` draws it exactly as macOS does, for glass. Without it, the lines are a little heavier, for the pages.
    void symbol(Rect box, std::string_view name, float size, Color c, Weight weight = Weight::regular, bool plain = false);
    void image(Rect r, const Image & image, float radius = 0, Fit fit = Fit::contain, float alpha = 1);

    // These last until the end of the scope: `auto c = canvas.clip(r);`
    struct [[nodiscard]] Scope : NoCopy {
        explicit Scope(CGContext * c) : cg(c) {}
        Scope(Scope && o) noexcept : cg(std::exchange(o.cg, nullptr)), layer(o.layer) {}
        ~Scope();
        CGContext * cg;
        bool        layer = false;
    };
    Scope clip(Rect r, float radius = 0);
    Scope clip(const Path & p);
    Scope alpha(float a);           // Makes a group transparent.
    Scope shadow(const Shadow & s);  // Under each shape in the scope.
    Scope transform(Point origin, float scale_x, float scale_y, float angle = 0);  // About the origin.
    // Blurs and fades what `f` draws in this area. For a short animation, because it makes a picture first.
    void soften(Rect r, float blur, float alpha, const Fn<void()> & f);

  private:
    CGContext * cg_, * paused_ = nullptr;
    Rect        dirty_;
    float       scale_, shadow_unit_;
    Scope       unit_{ nullptr };
};

// Frees the cached text, symbols, and fonts, after the last window closes.
void drop_drawing_caches();

}  // namespace cex::ui
