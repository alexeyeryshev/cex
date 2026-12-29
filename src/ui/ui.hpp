// An immediate-mode user interface. A view is one function that draws a window from the state of the app:
//
//     void view(Ui & ui) {
//         if (ui.button({ 20, 20, 90, 24 }, "Clear")) history.clear();
//         ui.canvas().text({ 20, 60, 300, 20 }, title, { .size = 17 }, ui.theme().text);
//     }
//
// The window calls the view in three kinds of passes:
//   event    One input event. Controls report "clicked" or "changed" only here, so actions run only here. Nothing draws.
//   layout   Before each frame. Measures the content and moves the animations.
//   draw     Draws the frame.
// After an event, or after `Window::redraw()`, the window draws one frame. Without events and animations the view does
// not run.
//
// Controls need no names. The place of the call in the source identifies a control, and a second call from the same
// place is the second control. Use `auto s = ui.scope(id);` for the items of a list that can change its order.
#pragma once
#include "../base/clock.hpp"
#include "canvas.hpp"
#include "menu.hpp"

#include <source_location>
#include <typeinfo>
#include <unordered_map>

namespace cex::ui {

using Id = uint64_t;

struct Here {
    std::source_location at;
    consteval Here(std::source_location l = std::source_location::current()) : at(l) {}
};

enum class Cursor : uint8_t { arrow, hand, text, cross, resize_x, resize_y, grab, grabbing, none };

struct Event {
    enum class Kind : uint8_t { none, move, down, up, right_down, scroll, pinch, key, modifiers, edit, drop, activate };
    Kind                     kind = Kind::none;
    Point                    at;      // The pointer.
    Point                    scroll;  // The distance of the fingers. For `pinch`, y is the change of the size: 0.1 is 10 % larger.
    int                      clicks = 0;
    Mods                     mods   = 0;
    KeyCode                  key    = 0;
    bool                     repeat = false;
    std::string              text;    // What the key types.
    std::vector<std::string> files;   // Dropped files.
    Id                       target = 0;  // For `activate`: VoiceOver or a test presses this control.
};

// How the pointer relates to one area.
struct Touch {
    bool  hover = false, press = false;
    bool  clicked = false, double_clicked = false, right_clicked = false;
    bool  dragging = false, dropped = false;  // The pointer moves with the button down, or this move ended now.
    Point start, at;                          // Where the press began, and the pointer now.
    Mods  mods = 0;
    Id    id   = 0;
};
struct TouchOptions {
    std::string_view label   = {};  // For VoiceOver and for tests.
    std::string_view value   = {};
    std::string_view role    = "button";  // button, switch, tab, row, text, field, link, slider, or image.
    std::string_view tooltip = {};
    Cursor           cursor  = Cursor::arrow;
    bool             enabled = true;
};

enum class Tone : uint8_t { plain, on_card, accent, danger };
struct ButtonOptions {
    std::string_view symbol  = {};
    Tone             tone    = Tone::plain;
    std::string_view tooltip = {};
    bool             enabled = true;
};
struct IconOptions {
    std::string_view       tooltip = {};  // Also the label for VoiceOver.
    float                  size    = size::caption;
    std::optional<Color>   color   = {};  // The color without a pointer. The default is `text3`.
    Weight                 weight  = Weight::regular;
    bool                   enabled = true;
};

struct FieldOptions {
    std::string_view     placeholder = {};
    Font                 font        = { .size = size::control };
    bool                 boxed       = true;   // Draws the rounded box.
    bool                 multiline   = false;  // Return adds a line, and ⌘Return submits.
    bool                 focus       = false;  // Takes the keyboard now, but not from a sheet above this field.
    bool                 select      = true;   // Selects the text at the start of the edit. The alternative is a caret after the text.
    std::string_view     label       = {};     // For VoiceOver. The default is the placeholder.
    size_t               max_bytes   = 0;
    std::optional<Color> color       = {};
};
struct FieldResult {
    bool changed = false, submitted = false, cancelled = false, focused = false;
};

struct Spring {
    float value = 0, velocity = 0;
};

struct ScrollState {
    float                offset = 0, content = 0, view = 0;
    std::optional<float> target;  // Set this to scroll there with an animation.
    // Shows a part of the content.
    void reveal(float top, float bottom, float margin = 8);
};

// A pane of glass above the view, for a toolbar or a popover. See glass.hpp for the controls on it.
struct Glass {
    float                radius = 16;
    bool                 dark   = true;
    Color                tint   = kClear;  // The color of the material.
    bool                 clear  = false;   // Clear glass for a pill. The default is frosted, for small text.
    bool                 edge   = true;    // A thin line at the edge. Without it, the view draws the edge of the pane.
    float                enter  = 1;       // A new pane grows from this scale.
    std::optional<Color> flat   = {};      // The fill in a picture of the view. The default is a sheet with a shadow.
};

// What a control of the view tells VoiceOver.
struct AxNode {
    Id          id = 0;
    Rect        rect;
    std::string role, label, value;
    bool        enabled = true;
};

// The services of the place where a view draws: a window, a row of a menu, or a test. Each one is optional.
class Host {
  public:
    virtual ~Host() = default;
    virtual void begin_edit(Id, const std::string & /*text*/, const FieldOptions &, const Theme &) {}
    virtual void place_edit(Rect, Rect /*clip*/) {}
    virtual void set_edit_text(const std::string &) {}
    [[nodiscard]] virtual std::string edit_text() const { return {}; }
    [[nodiscard]] virtual bool        draws_edit() const { return true; }  // The host draws the text of the active field.
    virtual void end_edit() {}
    virtual void show_menu(std::vector<MenuItem>, Point /*at*/) {}
    virtual void drag_files(std::vector<std::string> /*paths*/, Rect /*from*/, Image) {}
    virtual void set_cursor(Cursor) {}
    virtual void set_tooltip(const std::string &) {}
    virtual void redraw() {}
    virtual void haptic() {}  // A light tap of the trackpad.
    // Shows a pane until a layout pass does not ask for it. False if the host has no glass, so the view draws a stand-in.
    virtual bool place_glass(Id, Rect, const Glass &) { return false; }
};

struct TitleOptions {
    float size  = size::title;
    bool  quiet = false;  // The title of a section.
    Align align = Align::left;
};

class Ui : NoCopy {
  public:
    explicit Ui(Host * host = nullptr) : host_(host) {}

    [[nodiscard]] Canvas &      canvas() { return *canvas_; }
    [[nodiscard]] const Theme & theme() const { return theme_; }
    [[nodiscard]] Size          size() const { return size_; }
    [[nodiscard]] Rect          bounds() const { return { 0, 0, size_.w, size_.h }; }
    [[nodiscard]] const Event & event() const { return event_; }
    [[nodiscard]] Point         pointer() const { return pointer_; }
    [[nodiscard]] bool          drawing() const { return pass_ == Pass::draw; }
    [[nodiscard]] bool          handling() const { return pass_ == Pass::event; }
    [[nodiscard]] bool          key_window() const { return key_window_; }
    [[nodiscard]] double        time() const { return time_; }  // Seconds. For animations only.
    [[nodiscard]] Host *        host() const { return host_; }

    // --- Identity and state ---
    struct [[nodiscard]] Scope : NoCopy {
        Ui & ui;
        Id   before;
        Scope(Ui & u, Id key) : ui(u), before(u.scope_) { u.scope_ = u.mix_id(u.scope_, key); }
        ~Scope() { ui.scope_ = before; }
    };
    Scope scope(uint64_t key) { return { *this, key }; }
    Scope scope(std::string_view key) { return { *this, std::hash<std::string_view>{}(key) }; }

    // A value that belongs to the view and not to the app: `bool & open = ui.state<bool>();`. It starts as `T{}`.
    template <class T> T & state(Here here = {}) { return state_for<T>(id(here)); }

    // --- Animation ---
    // Moves to the target like a spring without a bounce. A higher `omega` is faster. The first call starts at the target.
    const Spring & spring(float target, float omega = 30, Here here = {});
    float          animate(float target, float omega = 30, Here here = {}) { return spring(target, omega, here).value; }
    float          animate(bool on, float omega = 30, Here here = {}) { return spring(on ? 1.f : 0.f, omega, here).value; }
    // Draws again after some time. Zero means the next frame of the display. 16 ms and 33 ms are an animation with fewer frames.
    void frame_after(std::chrono::milliseconds t);
    // Animations in this scope change only this area, so the window draws only this area again.
    struct [[nodiscard]] Area : NoCopy {
        Ui & ui;
        Rect before;
        Area(Ui & u, Rect r) : ui(u), before(std::exchange(u.area_, r)) {}
        ~Area() { ui.area_ = before; }
    };
    Area area(Rect r) { return { *this, r }; }
    // Another theme for a part of the view: `auto t = ui.themed(make_theme(true));` makes dark controls on a picture.
    struct [[nodiscard]] Themed : NoCopy {
        Ui &  ui;
        Theme before;
        Themed(Ui & u, const Theme & t) : ui(u), before(std::exchange(u.theme_, t)) {}
        ~Themed() { ui.theme_ = before; }
    };
    Themed themed(const Theme & t) { return { *this, t }; }
    // For an event pass: the look changed without a click, for example because the pointer moved.
    void redraw() { redraw_ = true; }
    // For an event pass: the cursor of a view that handles the pointer without `touch`.
    void cursor(Cursor c) { cursor_ = c; }
    void redraw(Rect area) { event_area_ = event_area_.unite(area); }
    // Feedback after a change of a setting.
    void haptic() {
        if (host_) host_->haptic();
    }

    // --- Input ---
    Touch touch(Rect r, const TouchOptions & o = {}, Here here = {});
    // True once for a key press. The first call takes the key.
    bool key(KeyCode k, Mods mods = 0);
    bool command(KeyCode k) { return key(k, mod::left_cmd); }  // ⌘ with a key, on both sides.
    // The text that the user types without a text field. Takes the key.
    std::string typed();
    void take_event() { took_event_ = true; }  // For an event that the view reads directly.
    [[nodiscard]] bool       editing() const { return focus_ != 0; }  // A text field has the keyboard.
    std::vector<std::string> dropped(Rect r);  // Files that the user dropped here.
    [[nodiscard]] bool       hovers(Rect r) const { return pointer_in(r); }

    // --- Titles ---
    // In the letters of the theme: gold capitals in Holy, and the font of macOS in the others.
    void  title(Rect box, std::string_view text, const TitleOptions & o = {});
    [[nodiscard]] float title_width(std::string_view text) const;  // Of the title of a page, with the space to the control after it.

    // Everything in the body is above the rest of the view, so the pointer does not reach controls behind `r`.
    void overlay(Rect r, const Fn<void()> & body);
    // An overlay on glass. The body draws on the pane.
    void glass(Rect r, const Glass & g, const Fn<void()> & body, Here here = {});
    // Limits drawing and input to an area.
    void clip(Rect r, const Fn<void()> & body, float radius = 0);
    // A view of content that is taller. The body gets the area of the content and returns the content height.
    ScrollState & scroll_area(Rect view, const Fn<float(Rect)> & body, Here here = {});
    // The arrows, Page Up, Page Down, Home, and End scroll. Call it after the controls that use these keys.
    void scroll_keys(ScrollState & s, float step = size::row);
    // Scrolls to the row with this title and lights it up for a moment. The rows of a card ask for their light with `lit`.
    void                reveal(std::string_view title) { reveal_ = title, reveal_start_ = -1; }
    [[nodiscard]] float lit(Rect row, std::string_view title);

    // --- Controls ---
    static float button_width(std::string_view label, std::string_view symbol = {});
    bool         button(Rect r, std::string_view label, const ButtonOptions & o = {}, Here here = {});
    bool         icon_button(Rect r, std::string_view symbol, const IconOptions & o = {}, Here here = {});
    bool         toggle(Rect r, bool on, std::string_view label, bool enabled = true, Here here = {});  // True after a click.
    static float segments_width(std::span<const std::string_view> labels);
    // Returns the new selection after a click.
    std::optional<int> segments(Rect r, std::span<const std::string_view> labels, int selected, std::string_view label = {}, int disabled = -1, Here here = {});
    std::optional<int> segments(Rect r, std::initializer_list<std::string_view> labels, int selected, std::string_view label = {}, int disabled = -1, Here here = {}) {
        return segments(r, std::span(labels.begin(), labels.size()), selected, label, disabled, here);
    }
    void         radio(Point center, bool on, const Touch & t, Here here = {});
    FieldResult  text_field(Rect r, std::string & text, const FieldOptions & o = {}, Here here = {});
    void         focus_none();
    // A native menu at a point of the view, or under an area.
    void         menu(Point at, std::vector<MenuItem> items);
    void         menu(Rect under, std::vector<MenuItem> items) { menu(Point{ under.x, under.bottom() + 4 }, std::move(items)); }

    // --- Parts of the look ---
    void card(Rect r, float radius = size::card_radius);
    void hover_pill(Rect row, const Touch & t, float radius = size::badge_radius);
    // A key of a keyboard. `press` is 1 while the key is down. Its height is 30 in the settings. The pointer moves its light.
    void keycap(Rect r, std::string_view label, float press = 0, std::string_view side = {}, std::string_view symbol = {}, Here here = {});
    static float keycap_width(std::string_view label, std::string_view side = {}, std::string_view symbol = {});  // For a height of 50.
    void chip(Rect r, std::string_view label, const Font & f = { .size = 10.5f, .weight = Weight::medium });
    void dot(Point center, Color c);
    void level_bars(Rect r, int lit);  // Three bars of a microphone level.
    void empty_state(Rect area, std::string_view symbol, std::string_view title, std::string_view detail);
    // A sheet above the window. Returns true when the user closes it with Escape or a click outside.
    bool sheet(Rect card, const Fn<void()> & body);
    // For an event pass: the event changed only the content of this sheet, so the window does not draw the rest again.
    void redraw_sheet(Rect card);

    // --- For the window and for tests ---
    enum class Pass : uint8_t { event, layout, draw };
    struct Frame {
        Size   size;
        Theme  theme;
        double time       = 0;
        bool   key_window = true;
    };
    // A draw pass for one `pane` of glass draws only this pane.
    void run(Pass pass, const Fn<void(Ui &)> & view, const Frame & f, Canvas & canvas, Event event = {}, Id pane = 0);
    [[nodiscard]] std::optional<std::chrono::milliseconds> next_frame() const { return next_frame_; }
    [[nodiscard]] const std::vector<AxNode> &              nodes() const { return nodes_; }
    [[nodiscard]] Rect                                     next_area() const { return next_area_; }  // Empty: everything.
    [[nodiscard]] Id                                       hovered() const { return hovered_; }
    [[nodiscard]] Rect                                     hovered_area() const { return hovered_area_; }
    [[nodiscard]] bool                                     took_event() const { return took_event_; }
    [[nodiscard]] bool                                     wants_redraw() const { return redraw_ || active_; }
    [[nodiscard]] Rect                                     event_area() const { return event_area_; }    // What the last event changed,
    [[nodiscard]] bool                                     event_area_is_all() const { return only_area_; }  // and nothing else.
    [[nodiscard]] bool                                     wants_event() const { return wants_event_; }  // A new field takes the keyboard in the next event pass.
    void set_pointer(Point p) { pointer_ = p; }

  private:
    [[nodiscard]] Font title_font(float size) const;

    struct Kept {
        std::shared_ptr<void>  value;
        const std::type_info * type  = nullptr;
        uint64_t               frame = 0;
    };
    struct Cover {
        Rect rect;
        int  level = 0;
        bool sheet = false;  // Nobody sees what is behind it.
    };
    static Id    mix_id(Id a, Id b) { return (a ^ (b + 0x9e3779b97f4a7c15u + (a << 6) + (a >> 2))) * 0xff51afd7ed558ccdu; }
    Id           id(const Here & here);
    Kept &       keep(Id id, const std::type_info & type);
    template <class T> T & state_for(Id id) {
        Kept & k = keep(id, typeid(T));
        if (!k.value) k.value = std::make_shared<T>();
        return *static_cast<T *>(k.value.get());
    }
    [[nodiscard]] bool pointer_in(Rect r) const;
    [[nodiscard]] bool behind_sheet() const;  // A sheet above this part takes the keys.
    void               node(Id id, Rect r, const TouchOptions & o);

    Host *                         host_;
    Pass                           pass_ = Pass::layout;
    Canvas *                       canvas_ = nullptr, * pane_canvas_ = nullptr;
    Id                             pane_ = 0;
    bool                           real_glass_ = false, behind_ = false;  // `behind_`: a sheet above this part covers this frame.
    Theme                          theme_;
    Size                           size_;
    Event                          event_;
    Point                          pointer_{ -1e6f, -1e6f }, press_start_;
    double                         time_ = 0, step_ = 0;
    bool                           key_window_ = true, took_event_ = false, moved_ = false, redraw_ = false, wants_event_ = false, only_area_ = false;
    Id                             scope_ = 0, active_ = 0, focus_ = 0, hovered_ = 0;
    Rect                           area_, next_area_, hovered_area_, event_area_;
    struct {
        ScrollState * state = nullptr;
        float         top   = 0;  // Of the content, in the window.
    }                              scroll_;  // The scroll area that runs now.
    std::string                    reveal_;
    double                         reveal_start_ = -1;
    int                            level_ = 0;
    uint64_t                       frame_ = 0;
    std::vector<Rect>              clips_;
    std::vector<Cover>             covers_, new_covers_;
    std::unordered_map<Id, int>    calls_;  // How many times each place ran in this pass.
    std::unordered_map<Id, Kept>   kept_;
    std::vector<AxNode>            nodes_;
    std::optional<std::chrono::milliseconds> next_frame_;
    Cursor                         cursor_ = Cursor::arrow;
    std::string                    tooltip_;
};

}  // namespace cex::ui
