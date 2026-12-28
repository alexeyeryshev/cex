// The ink that the user draws over the screen, and the trace of the laser pointer. This part knows no window: it gets what
// the user does, and it gives shapes to show and strokes to keep.
//
//     Pen pen({ 1512, 982 });                       // The size of the screen in points.
//     pen.handle(event, now);                       // While Shift is down, the pointer draws without a button.
//     for (const Shape & s : pen.shapes(now)) canvas.fill(s.path, s.color);
//     a.strokes = pen.strokes();
//
// All times are capture times in milliseconds, and all points are in the canvas.
#pragma once
#include "../input/binding.hpp"
#include "../ui/ui.hpp"
#include "keyframes.hpp"

namespace cex::annotate {

inline constexpr float     kInkWidth = 4.5f;
inline constexpr ui::Color kPenColor = ui::rgb(0xff3b30), kLaserColor = ui::rgb(0xff2930);

struct Shape {
    ui::Path  path;
    ui::Color color;
};

// How long ink stays after the user lifts the pen, and how long it fades.
struct InkLife {
    int64_t stay = 650, fade = 650;
};

class Pen {
  public:
    // Shift can be a part of the shortcut that starts the capture. It draws only after the user releases it one time.
    explicit Pen(ui::Size canvas, Mods held = 0, InkLife life = {}) : size_(canvas), life_(life), mods_(held), types_(held & mod::shift) {}

    // What the user does. Returns true if the event is only for the pen: Escape ends the pen mode.
    bool handle(const ui::Event & e, int64_t now);
    void modifiers(Mods held, int64_t now);
    void key(int64_t now);             // Another key is down, so Shift makes a capital letter.
    void hold(bool on, int64_t now);   // The shortcut of the capture is down. It draws, as Shift does.
    void lock(bool on, int64_t now);   // The pen button: the pointer draws while its button is down.
    void move(ui::Point at, int64_t now);
    void press(ui::Point at, int64_t now);
    void release(ui::Point at, int64_t now);
    void lift(int64_t now);            // Ends the stroke.
    void clear();                      // Forgets everything.

    struct Mode {
        bool locked = false, held = false, laser = false, draws = false;
        bool operator==(const Mode &) const = default;
    };
    [[nodiscard]] Mode                        mode() const;
    [[nodiscard]] bool                        moves() const { return !traces_.empty(); }  // The shapes change with the time.
    std::vector<Shape>                        shapes(int64_t now);                        // From back to front.
    [[nodiscard]] const std::vector<Stroke> & strokes() const { return strokes_; }
    [[nodiscard]] const std::vector<Event> &  clicks() const { return clicks_; }          // Clicks that go to the app below.

  private:
    struct Dab {
        ui::Point at;
        int64_t   t = 0;
    };
    struct Trace {
        bool                    laser = false;
        std::vector<Dab>        dabs  = {};
        int64_t                 end   = 0;
        std::optional<ui::Path> whole = {};  // Of complete ink, which does not change.
    };
    void               update(int64_t now);
    void               begin(ui::Point at, bool laser, int64_t now);
    void               add(ui::Point at, int64_t now);
    [[nodiscard]] bool inside(ui::Point p) const { return ui::Rect{ 0, 0, size_.w, size_.h }.contains(p); }

    ui::Size                 size_;
    InkLife                  life_;
    Mods                     mods_;
    bool                     types_;  // Shift belongs to a text or to a shortcut.
    bool                     hold_ = false, lock_ = false, free_ = false, laser_ = false, down_ = false;  // `free_`: draws without a button.
    ui::Point                at_{ -1, -1 };
    std::optional<ui::Point> anchor_;
    std::vector<Trace>       traces_;  // What is visible. While the pen is down, the last one grows.
    std::vector<Stroke>      strokes_;
    std::vector<Event>       clicks_;
};

}  // namespace cex::annotate
