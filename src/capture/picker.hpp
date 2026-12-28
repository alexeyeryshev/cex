// The user selects what to capture: an area, a window, or a screen. An overlay covers all screens.
//
//     picker = std::make_unique<Picker>(Picker::Options{ .mode = CaptureMode::area }, co_await freeze_screens());
//     picker->done = [&](std::optional<Selection> s) { ... };  // Empty after Escape. Destroy the picker with `on_main`.
//
// `PickerView` is the part without windows, so a test can use it on a `Stage`.
#pragma once
#include "../ui/window.hpp"
#include "screenshot.hpp"

#include <array>

namespace cex {

enum class CaptureMode : uint8_t { area, window, screen, record, text };
template <> inline constexpr auto kNames<CaptureMode> = names<CaptureMode>({
    { CaptureMode::area, "area" },        { CaptureMode::area, "screenshot" },    { CaptureMode::window, "window" },     { CaptureMode::window, "win" },
    { CaptureMode::screen, "screen" },    { CaptureMode::screen, "full_screen" }, { CaptureMode::screen, "full-screen" }, { CaptureMode::screen, "fullscreen" },
    { CaptureMode::record, "record" },    { CaptureMode::record, "recording" },   { CaptureMode::record, "video" },      { CaptureMode::text, "text" },
    { CaptureMode::text, "ocr" },         { CaptureMode::text, "ocr_text" },      { CaptureMode::text, "ocr-text" },
});

// The user selects an area, a screen, or a text on a picture of the screen, and a window or a movie on the living screen.
constexpr bool shows_frozen(CaptureMode m) { return m != CaptureMode::window && m != CaptureMode::record; }

struct Selection {
    CaptureMode mode = CaptureMode::area;
    ShotTarget  target;
    bool        mic = false, system_audio = false;  // What a recording listens to.
};

// The area that a drag selects in a screen of this size. Empty for a click. A recording has at least 36 × 36 points.
ui::Rect selected_area(ui::Point from, ui::Point to, ui::Size screen, bool recording);
// The place of a label: in the center of its target, or next to the pointer, on the side that points away from the target.
ui::Rect label_frame(ui::Rect target, ui::Size label, ui::Size screen, std::optional<ui::Point> pointer = {});

class PickerView : NoCopy {
  public:
    struct Options {
        CaptureMode mode = CaptureMode::area;
        bool        mic = true, system_audio = false;
    };
    struct Screen {
        uint32_t    id = 0;
        std::string name;
        ui::Rect    frame;  // In screen points.
        ui::Image   frozen;
        // The parts that moved in the last pass: the selection, the pointer, its label, and the hint.
        std::array<ui::Rect, 4>  parts;
        std::optional<ui::Point> pointer;  // On this screen.
    };
    PickerView(Options options, std::vector<Screen> all, size_t with_toolbar = 0) : screens(std::move(all)), options_(options), toolbar_screen_(with_toolbar) { set_mode(options.mode); }

    void draw(ui::Ui & ui, size_t screen);  // The overlay of one screen.
    // Also for keys that arrive while another app has the keyboard. False if the picker does not use the key.
    bool key(KeyCode k, Mods mods, bool repeat = false);
    void set_mode(CaptureMode mode);
    [[nodiscard]] const Options & options() const { return options_; }
    [[nodiscard]] bool            shows_frozen() const { return cex::shows_frozen(options_.mode); }

    std::vector<Screen>                screens;
    std::vector<OpenWindow>            windows;                      // From front to back.
    Fn<std::vector<OpenWindow>()>      read_windows = open_windows;  // Each change to the window mode reads them again.
    Fn<void(std::optional<Selection>)> done;
    Fn<void()>                         changed;                      // All screens must draw again.
    Fn<void(size_t, ui::Rect)>         dirty;                        // A part of one screen must draw again.

  private:
    void                             handle(ui::Ui & ui, Screen & s);
    std::array<ui::Rect, 4>          scene(ui::Ui & ui, const Screen & s) const;
    ui::Rect                         label(ui::Ui & ui, const Screen & s, std::string_view name, std::string_view value, ui::Rect target, bool at_pointer) const;
    void                             toolbar(ui::Ui & ui);
    void                             finish(std::optional<ShotTarget> target);
    bool                             hover();  // Finds the window under the pointer. True if it is another one.
    [[nodiscard]] const OpenWindow * window_at(ui::Point screen_point) const;
    [[nodiscard]] bool               selects_area() const { return options_.mode != CaptureMode::window && options_.mode != CaptureMode::screen; }

    Options                  options_;
    size_t                   toolbar_screen_;
    ui::Rect                 toolbar_;            // In its screen.
    std::optional<ui::Point> drag_from_;          // On the screen that has the pointer.
    uint32_t                 hovered_window_ = 0;
    bool                     loupe_ = false, finished_ = false;
};

class Picker : NoCopy {
  public:
    using Options = PickerView::Options;
    Picker(Options options, std::vector<FrozenScreen> frozen);
    ~Picker();
    void set_frozen(std::vector<FrozenScreen> frozen);  // If the pictures are late.
    bool key(KeyCode k, Mods mods, bool repeat = false) { return view_.key(k, mods, repeat); }
    [[nodiscard]] const std::vector<FrozenScreen> & frozen() const { return frozen_; }

    Fn<void(std::optional<Selection>)> done;

  private:
    void show_frozen();

    PickerView                               view_;
    std::vector<FrozenScreen>                frozen_;
    std::vector<std::unique_ptr<ui::Window>> pictures_, windows_;  // For each screen the frozen picture, and the overlay above it.
};

}  // namespace cex
