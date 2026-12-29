// All that the HUD shows, without a window: the pill with the waveform or with Live Words, its buttons, and the message of an error. The Appearance
// page shows it too.
//
//   Indicator pill;
//   pill.look = Look::of(settings, live_words);
//   pill.step(dt, { .mode = Mode::listening, .level = 0.4f, .text = "hello" }, { 200, 60 });
//   Sketch s;
//   pill.draw(s);
#pragma once
#include "controls.hpp"
#include "oscilloscope.hpp"
#include "rim.hpp"
#include "words.hpp"

namespace cex::hud {

struct Look {
    Scope     scope     = Scope::hex_pearl;
    HudMotion motion    = HudMotion::glass_sonar;
    Rim       rim       = Rim::sanguine;
    float     height    = 28;     // Of the pill with the waveform.
    float     max_width = 420;    // Of the pill with words.
    bool      words     = false;  // Live Words in place of the waveform.
    static Look of(const Settings & s, bool words);
};

class Indicator {
  public:
    struct Now {
        Mode                mode  = Mode::hidden;
        float               level = 0;  // Of the voice, 0 to 1.
        std::string_view    text, message;
        Controls::Recording recording = Controls::Recording::none;
        Point               pointer{ -1e6f, -1e6f };
    };

    Look look;
    // Moves the time forward. `center` is the center of the pill, and a message shows above or below it. Returns false when the pill is hidden and rests.
    bool step(float dt, const Now & now, Point center, bool message_above = true);
    // `on_glass`: native glass is behind the picture. The caller draws the whole picture with the strength `alpha()`.
    void draw(Sketch & s, bool on_glass = false) const;

    [[nodiscard]] float  alpha() const { return pose_.afterglow > 0.004f ? 1 : pose_.alpha; }
    [[nodiscard]] Rect   pill() const { return controls.open() ? controls.pill() : body_; }
    [[nodiscard]] float  glass_alpha() const { return pose_.afterglow > 0.004f ? pose_.alpha : 1; }
    [[nodiscard]] bool   shows_words() const { return shows_words_; }
    [[nodiscard]] const Oscilloscope & scope() const { return scope_; }
    Controls controls;

  private:
    void clear();
    void draw_message(Sketch & s) const;

    Oscilloscope scope_;
    Words        words_;
    RimLight     rim_;
    Pose         pose_;
    Point        center_;
    Rect         body_;  // The pill without the buttons.
    std::string  message_;
    float        caption_ = 0, saying_ = 0;  // How much the words and the message show.
    bool         shows_words_ = false, message_above_ = true;
};

}  // namespace cex::hud
