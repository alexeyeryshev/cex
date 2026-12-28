// The controls of a recording, on glass above all windows: a bar while it runs, and a pill while the movie is completed.
// The recording does not contain them.
//
//     RecordingHud hud(controls);
//     hud.elapsed = [&] { return recorder.elapsed(); };
//     hud.level   = [&](rec::Track t) { return recorder.level(t); };
//     stop        = hud.stop.connect([&] { recorder.stop(); });
//     hud.show(RecordingHud::Show::live, display);
//
// Main thread only. A test draws the HUD on a `Stage`.
#pragma once
#include "../ui/voice_meter.hpp"
#include "../ui/window.hpp"
#include "camera.hpp"
#include "stream.hpp"

namespace cex {

// What the user changes before and during a recording.
struct RecordingControls {
    RecordingOptions options;
    CameraFrame      frame = CameraFrame::circle;
    std::string      camera_id;
    bool             camera = false, drawing = false;
    // Off for the full recording, because it started without this sound, or because the app has no camera.
    bool             no_microphone = false, no_system_audio = false, no_camera = false;
};

class RecordingHud : NoCopy {
  public:
    enum class Show : uint8_t { nothing, live, processing };

    explicit RecordingHud(RecordingControls & controls, bool windows = true) : controls_(controls), windows_(windows) {}
    void show(Show what, uint32_t display = 0);  // Display 0: the display with the pointer.
    void draw(ui::Ui & ui);
    void refresh();  // The controls changed.

    Fn<std::chrono::milliseconds()> elapsed;
    Fn<float(rec::Track)>           level;    // The loudness, from 0 to 1.
    Signal<>                        changed;  // The user pressed a control.
    Signal<>                        stop, discard;

    // The part of the window without the space for the shadow of the glass.
    static constexpr ui::Rect kBar{ 28, 24, 344, 44 };
    static constexpr ui::Size kWindow{ kBar.w + 2 * kBar.x, kBar.y + kBar.h + 44 };

  private:
    void draw_bar(ui::Ui & ui, ui::Rect bar);
    void draw_processing(ui::Ui & ui, ui::Rect pill);
    void draw_meter(ui::Ui & ui, ui::Rect r);

    RecordingControls &         controls_;
    bool                        windows_;
    Show                        show_ = Show::nothing;
    std::unique_ptr<ui::Window> window_;
    ui::Rect                    frame_;  // Of the window.
    ui::VoiceMeter              meter_;
    double                      metered_ = 0, asked_ = 0;  // The time of the last step of the meter, and of the last touch during the question.
    bool                        asks_ = false, touched_ = false;  // "Discard" or "Keep Recording".
};

}  // namespace cex
