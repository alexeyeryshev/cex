// The question before a recording: what to record, and with which sound, camera, and effects. The user draws an area on the
// screen, moves it, and changes the options on a card next to it. Hex 4 contains this card, but nothing opens it there.
//
//     RecordingSetup setup(recording.prepare());
//     setup.done = [&](auto target) { if (target) recording.record(*target); };   // Empty after Escape. The setup is closed then.
//     setup.open();
//
// Main thread only. A test draws the setup on a `Stage`.
#pragma once
#include "hud.hpp"

namespace cex {

// The change of an area by a drag. `dx` and `dy` tell which edges move: -1 is left or top, 1 is right or bottom. Without an
// edge, the full area moves. It stays in the room, and its sides have at least 32 points.
ui::Rect dragged_area(ui::Rect area, int dx, int dy, ui::Point by, ui::Size room);

class RecordingSetup : NoCopy {
  public:
    enum class Mode : uint8_t { area, window, screen };
    enum class Menu : uint8_t { none, microphone, camera, options };

    explicit RecordingSetup(RecordingControls & controls, bool windows = true) : controls_(controls), windows_(windows) {}
    void open(uint32_t display = 0);  // Display 0: the display with the pointer.
    void close();
    void draw(ui::Ui & ui);

    Fn<void(std::optional<RecordingTarget>)> done;
    Fn<void()>                               choose_window;  // Shows a picker instead. Without it, there is no "Window".
    Signal<>                                 changed;        // The user changed the controls.
    std::vector<Camera>                      microphones, cameras;  // `open` reads them from macOS.

    // Where the card is on a screen of this size.
    static ui::Rect card_frame(ui::Size screen);

  private:
    void finish(bool record);
    void keys(ui::Ui & ui);
    void drag(ui::Ui & ui);
    void draw_area(ui::Ui & ui);
    void draw_card(ui::Ui & ui, ui::Rect card);
    void draw_menu(ui::Ui & ui, ui::Rect card);
    void draw_devices(ui::Ui & ui, ui::Rect r);
    void draw_options(ui::Ui & ui, ui::Rect r);
    void toggle(bool & value) { value = !value, changed(); }

    RecordingControls &         controls_;
    bool                        windows_;
    std::unique_ptr<ui::Window> window_;
    ui::Screen                  screen_;
    Mode                        mode_ = Mode::area;
    Menu                        menu_ = Menu::none;
    int                         page_ = -1;     // Of the options. -1 is the first page.
    ui::Rect                    area_, before_;  // On the screen: now, and before the drag. Empty until the user draws it.
    std::optional<std::array<int, 2>> edges_;   // That a drag moves. Empty: the drag draws a new area.
    bool                        drags_ = false;
    Alive                       alive_;
};

}  // namespace cex
