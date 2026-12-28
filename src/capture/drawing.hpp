// The document of the screenshot editor: marks on a picture, a crop, and a backdrop, with undo. No window, no pixels.
//
//     Drawing d({ 1200, 800 }, 2);          // The size of the picture, and its pixels for each point.
//     d.tool = Tool::arrow;
//     d.press({ 100, 100 }, fit);           // The pointer, in pixels of the picture.
//     d.drag({ 300, 200 });
//     d.release();                          // d.now().marks has an arrow.
//     d.undo();
#pragma once
#include "../ui/canvas.hpp"

namespace cex::shot {

using ui::Point, ui::Rect, ui::Size;

enum class Tool : uint8_t { select, pen, line, arrow, shape, highlight, spotlight, redact, text, step, crop };
enum class Shape : uint8_t { rectangle, rounded, ellipse };
enum class Lettering : uint8_t { standard, rounded, outlined, mono, label, mono_label, pill };
enum class Mask : uint8_t { pixelate, secure, smooth, black };

struct ToolInfo {
    Tool             tool;
    std::string_view name, symbol;
    char             key;
};
inline constexpr ToolInfo kTools[] = {
    { Tool::select, "Select", "cursorarrow", 'v' },
    { Tool::pen, "Pen", "scribble.variable", 'p' },
    { Tool::line, "Line", "line.diagonal", 'l' },
    { Tool::arrow, "Arrow", "arrow.up.right", 'a' },
    { Tool::shape, "Shape", "rectangle", 'r' },
    { Tool::highlight, "Highlight", "highlighter", 'h' },
    { Tool::spotlight, "Spotlight", "flashlight.on.fill", 's' },
    { Tool::redact, "Redact", "text.redaction", 'b' },
    { Tool::text, "Text", "textformat", 't' },
    { Tool::step, "Step", "1.circle", 'n' },
    { Tool::crop, "Crop", "crop", 'c' },
};
constexpr const ToolInfo & info(Tool t) { return kTools[std::to_underlying(t)]; }

struct Style {
    uint32_t  color      = 0xed3838;
    int       size       = 4;  // Of a line or of the letters, in points.
    Shape     shape      = Shape::rectangle;
    Lettering lettering  = Lettering::standard;
    Mask      mask       = Mask::black;
    int       opacity    = 40, background = 100, strength = 40;  // Percent: of a highlight, behind a label, of a mask.
    bool      filled     = false;
    bool      operator==(const Style &) const = default;
};
constexpr bool     has_background(Lettering l) { return l >= Lettering::label; }
constexpr uint32_t contrast(uint32_t rgb) { return 30 * (rgb >> 16) + 59 * (rgb >> 8 & 255) + 11 * (rgb & 255) > 15000 ? 0x171717 : 0xffffff; }
ui::Font           font_of(const Style & s, float scale);

struct Mark {
    Tool               tool = Tool::arrow;
    std::vector<Point> points;      // Both ends, two corners, the way of a pen, or the place of a text or a step.
    Style              style;
    std::string        text   = {};  // Or the comment of an arrow.
    int                number = 0;   // Of a step.
    bool               operator==(const Mark &) const = default;
};
// `scale` is the number of pixels for each point of the screenshot.
Rect  bounds(const Mark & m, float scale);
bool  hits(const Mark & m, Point p, float scale);
float step_radius(const Style & s, float scale);

struct Backdrop {
    std::string_view name;
    uint32_t         from = 0, to = 0;
};
inline constexpr Backdrop kBackdrops[] = { { "No Backdrop" }, { "Indigo", 0x22304f, 0x4e4a8a }, { "Teal", 0x153b4c, 0x2b7a78 }, { "Rose", 0x5a2a4c, 0xb5535c }, { "Mist", 0xdce3f0, 0xbfcbe2 } };

// Everything that an undo brings back. Copies share the marks, so many of them need little memory.
struct State {
    std::vector<std::shared_ptr<const Mark>> marks;  // From back to front.
    std::optional<Rect>                      crop;
    int                                      dim = 40, backdrop = 0, selected = -1;  // How dark the spotlight is. The index of a backdrop and of a mark.
};

class Drawing {
  public:
    Drawing(Size picture, float scale);

    const Size                 size;
    const float                scale;
    Tool                       tool = Tool::arrow;
    [[nodiscard]] const State & now() const { return now_; }
    [[nodiscard]] const Mark *  selected() const { return now_.selected < 0 ? nullptr : now_.marks[static_cast<size_t>(now_.selected)].get(); }
    [[nodiscard]] const std::optional<Mark> & draft() const { return draft_; }  // The mark that the user draws now.
    [[nodiscard]] Rect          area() const { return now_.crop.value_or(Rect{ 0, 0, size.w, size.h }); }

    void pick(Tool t);
    void select(int mark) { now_.selected = mark; }
    // The style of the selected mark, or of the tool. A change of a mark is one step for undo.
    [[nodiscard]] const Style & style() const;
    [[nodiscard]] Tool          styled_tool() const;  // The tool that this style belongs to.
    void                        set_style(const Style & s, bool step = true);
    void                        set_dim(int percent, bool step = true);

    // The pointer. `fit` is the size of a pixel on the screen, because the handles have a fixed size there.
    void press(Point p, float fit);
    void drag(Point p);
    int  release();  // The index of a new mark, or -1.
    [[nodiscard]] int mark_at(Point p) const;

    void add(Mark m);
    void set_text(int mark, std::string text);
    void erase(int mark);
    void set_crop(std::optional<Rect> crop);
    void set_backdrop(int index);
    void clear();
    void save();  // The next change is a new step for undo.
    bool undo() { return travel(undo_, redo_); }
    bool redo() { return travel(redo_, undo_); }
    [[nodiscard]] bool can_undo() const { return !undo_.empty(); }
    [[nodiscard]] bool can_redo() const { return !redo_.empty(); }

  private:
    enum class Grip : uint8_t { none, draw, move, resize, crop };
    void replace(int mark, Mark m) { now_.marks[static_cast<size_t>(mark)] = std::make_shared<const Mark>(std::move(m)); }
    bool travel(std::vector<State> & from, std::vector<State> & to);
    void let_go() { grip_ = Grip::none, draft_.reset(); }  // A drag ends, because the marks change under it.

    State                now_;
    std::vector<State>   undo_, redo_;
    std::array<Style, std::size(kTools)> styles_;
    std::optional<Mark>  draft_;
    Grip                 grip_ = Grip::none;
    int                  handle_ = 0;
    bool                 saved_  = false;  // This drag is a step for undo.
    Point                start_;
    Rect                 start_rect_;
    std::shared_ptr<const Mark> start_mark_;
};

// The new crop during a drag. The handles 0 to 7 go around from the top left, and 8 moves the crop.
Rect drag_crop(Rect start, Point from, Point to, int handle, Size picture);

}  // namespace cex::shot
