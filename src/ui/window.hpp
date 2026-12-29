// Native windows that show a view, and pictures of a view for tests.
#pragma once
#include "../base/signal.hpp"
#include "ui.hpp"

#include <array>

#ifdef __OBJC__
@class NSWindow;
@class NSView;
#endif

namespace cex::ui {

using View = Fn<void(Ui &)>;

// For `WindowOptions::above`: above the menus, the tooltips, and the status panels of other apps, but below the tools for accessibility. The drawing of
// a capture adds 8, the bar of a recording 10, and the island of an annotation 12.
inline constexpr int kAboveMenus = 975;

struct WindowOptions {
    enum class Kind : uint8_t {
        standard,  // A normal window with a title bar that the view draws behind.
        panel,     // Floats above other apps and does not activate the app. No title bar.
        overlay,   // Like a panel, above everything, also above the menu bar.
    };
    Kind                kind = Kind::standard;
    std::string         title;
    std::optional<Rect> frame;                    // In screen points, with the origin at the top left of the main screen. The default is the center.
    Size                size{ size::window_w, size::window_h }, min_size{};
    bool                resizable     = true;
    bool                frameless     = false;    // A standard window without a title bar and without the round buttons.
    bool                clear         = false;    // The view draws the background, and other windows show through.
    bool                shadow        = true;
    bool                takes_keys    = true;     // A panel can take the keyboard without the app becoming active.
    int                 above         = 0;        // A panel with a higher number covers the other panels.
    bool                ignores_mouse = false;
    bool                draggable     = false;    // The user moves the window with any area that has no control.
    bool                hidden_in_captures = false;
    bool                all_spaces    = true;     // For panels.
    std::string         autosave;                 // Remembers the frame under this name.
};

class Window : NoCopy {
  public:
    Window(WindowOptions options, View view);
    ~Window();  // Closes the window.

    void show(bool activate = true);
    void hide();
    [[nodiscard]] bool visible() const;
    [[nodiscard]] bool key() const;  // The window has the keyboard.
    // The state of the app changed.
    void redraw();
    void redraw(Rect area);
    void set_theme(const Theme & t);
    [[nodiscard]] Rect frame() const;  // In screen points, like in the options.
    void               set_frame(Rect r, std::chrono::milliseconds animation = {});
    void               set_ignores_mouse(bool on);
    void               take_keys(bool on);  // For a panel: takes the keyboard, or gives it back to the app that had it.
    void               set_title(const std::string & title);
    void               set_alpha(float a, std::chrono::milliseconds animation = {});
    [[nodiscard]] Ui & ui();

    Signal<> closed;       // The user closed the window. Destroy it here with `on_main`.
    Signal<> key_changed;  // The window got or lost the keyboard.

#ifdef __OBJC__
    [[nodiscard]] NSWindow * native() const;
    [[nodiscard]] NSView *   content() const;
#endif

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// The screen that contains the point, or the main screen. Screen points have their origin at the top left of the main screen.
struct Screen {
    Rect     frame, visible;  // `visible` is without the menu bar and the Dock.
    float    scale = 2, notch = 0, notch_height = 0;  // `notch` is the width of the camera housing, or 0.
    uint32_t id = 0;
};
std::vector<Screen> screens();
Screen              screen_at(Point p);
Point               screen_pointer();
bool                system_is_dark();
// The user changed the appearance of macOS, or the time of the day did.
[[nodiscard]] Subscription on_system_appearance(Fn<void()> f);
// Calls `f` with the theme now, and again after the user changes it in the settings or in macOS.
[[nodiscard]] std::array<Subscription, 2> follow_theme(SettingsStore & settings, Fn<void(const Theme &)> f);
bool                reduce_motion();

// Runs a view without a window: for tests, and for pictures of the app.
class Stage : NoCopy {
  public:
    Stage(View view, Size size, const Theme & theme, float scale = 2);
    void send(Event e);
    void pointer(Point p) { send({ .kind = Event::Kind::move, .at = p }); }
    void key(KeyCode k, Mods mods = 0, std::string text = {}) { send({ .kind = Event::Kind::key, .mods = mods, .key = k, .text = std::move(text) }); }
    void click(Point p);
    // Presses the control with this label. Returns false if the view does not show it.
    bool                                press(std::string_view label);
    void                                type(std::string_view text);  // Replaces the text of the active field.
    [[nodiscard]] std::vector<MenuItem> take_menu();                  // The last menu that the view opened.
    [[nodiscard]] const AxNode *        find(std::string_view label) const;
    void                                advance(double seconds);  // Runs the animations.
    Result<>                            save_png(const std::string & path);
    [[nodiscard]] std::vector<uint32_t> pixels();                 // RGBA, row by row.
    [[nodiscard]] Ui &                  ui() { return ui_; }

  private:
    void draw(Rect dirty = {});  // Empty: everything.
    struct Bitmap;
    struct Input;
    std::shared_ptr<Bitmap> bitmap_;
    std::shared_ptr<Input>  input_;
    View                    view_;
    Size                    size_;
    Theme                   theme_;
    float                   scale_;
    double                  time_ = 0;
    Ui                      ui_;
};

}  // namespace cex::ui
