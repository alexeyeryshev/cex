// The HUD: a small pill above all windows during a dictation. It shows the voice or the words, two buttons for the pointer, and errors.
// Main thread only.
//
//   Hud hud(settings, [&] { return can_stream(models, *settings); });   // From appearance.hpp.
//   auto a = dictation.changed.connect([&](const DictationStatus & s) { hud.show(s); });
//   auto b = hud.finish.connect([&] { dictation.stop(); });
//   listener = microphone.listen(240ms, [&](const AudioBlock & b) { hud.level(b); ... });
//   hud.tap(Cue::done);
//
// Before the first dictation nothing exists: no window and no Metal device. The HUD draws only while it is visible. It frees its memory after a
// minute without a dictation.
#pragma once
#include "../base/async.hpp"
#include "../dictation/dictation.hpp"
#include "../media/media.hpp"
#include "host.hpp"
#include "placement.hpp"

namespace cex {

class Hud : NoCopy {
  public:
    // `live_words` says whether the model of the user can write during the recording.
    explicit Hud(SettingsStore & settings, Fn<bool()> live_words = [] { return true; }, std::unique_ptr<hud::Host> host = hud::make_host());

    void show(const DictationStatus & status);  // After each change.
    void level(const AudioBlock & block);       // Each block of the microphone.
    void tap(Cue cue);                          // A light tap of the trackpad, together with the sound of the cue.

    // Shows the pill for some seconds with a voice that is not real, or with the microphone if it is open. `hidden` ends the preview.
    void               preview(hud::Mode mode);
    [[nodiscard]] bool previews() const { return preview_left_ > 0; }

    [[nodiscard]] bool visible() const { return visible_; }
    [[nodiscard]] bool has_pointer() const { return has_pointer_; }  // The next click is for a button of the HUD.
    // Another glass for the waveform until the end of the app: regular, clear, smoked, pure, or crystal.
    bool material(std::string_view name);
    // For work on the shaders while the app runs: compiles another file in the background and draws with it until the end of the app. An empty path
    // is the file of the app. After an error, the old shaders stay, and the error has the lines of the compiler.
    Task<Result<>> load_shaders(std::string path);

    Signal<> cancel, lock, finish;  // The user pressed a button.
    Signal<> preview_changed;

  private:
    void update();          // The status, the settings, or the preview changed.
    void place();
    void step(float dt);
    void hide();
    void buttons(ui::Ui & ui);
    void end_preview();
    [[nodiscard]] hud::Place               target() const;  // Where the settings want the pill on this screen.
    [[nodiscard]] hud::Mode                mode() const;
    [[nodiscard]] hud::Controls::Recording recording() const;

    SettingsStore &            settings_;
    Fn<bool()>                 live_words_;
    DictationStatus            status_;
    hud::Loudness              loudness_;
    float                      level_ = 0, silence_ = 1e6f;  // The voice, and the seconds since the last block.
    hud::Mode                  preview_      = hud::Mode::hidden;
    float                      preview_left_ = 0;  // Seconds.
    hud::Indicator             pill_;
    hud::Material              material_;
    hud::Place                 place_;
    hud::FollowedScreen        screen_;
    std::optional<double>      last_frame_;
    bool                       visible_ = false, has_pointer_ = false;
    Subscription               settings_changed_;
    Timer                      free_later_, stranded_;  // `stranded_` hides a pill that gets no frames for its way out.
    std::optional<Alive>       shader_load_;  // Of the last `load_shaders`.
    std::unique_ptr<hud::Host> host_;  // The last member: its callbacks use the others.
};

}  // namespace cex
