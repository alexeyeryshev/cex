// How the waveform pill comes, works, and leaves. Each preset of `HudMotion` is a set of functions of the time.
#pragma once
#include "../store/settings.hpp"

namespace cex::hud {

enum class Mode : uint8_t { hidden, listening, processing, error };

// The shape and the light of the pill at one moment.
struct Pose {
    float sx = 1, sy = 1, dy = 0, alpha = 1;  // `dy` moves the pill to the edge of the screen.
    float flash = 0, prism = 0;               // Light on the rim.
    float comet = 0, comet_alpha = 0;         // A light that runs around the rim. One lap is 1.
    float glints = 0, glints_alpha = 0;       // Two lights between the center (0) and the ends (1).
    float scan = 0, scan_alpha = 0;           // A bright column of dots, from -1 to 1.
    float ripple = 0, ripple_alpha = 0;       // A bright ring of dots. 1 is half the width.
    float reveal = 2;                         // Only the dots inside this radius show. 2 shows all of them.
    float filament = 0, afterglow = 0;        // The line and the last point of a tube that goes on or off.
};

struct Motion {
    struct Spring {
        float omega = 28, damping = 1;
    };
    struct Now {
        float t     = 0;            // Seconds in the mode.
        float scale = 1;            // The size from the common spring for "comes" and "leaves".
        bool  after_work = false;   // It leaves after the processing.
    };
    using Curve = Pose (*)(const Now &);

    float  start_width = 112, work_width = 76;  // Points. 0 means the height, so the pill is a circle.
    Spring width, work;                         // How the width changes.
    // The time to leave: after the recording, and after the processing. 0 means that the pill leaves with the common spring.
    float  exit = 0, work_exit = exit;
    float  fade = 0, work_fade = fade, fade_end = 0.98f;  // The pill fades between these parts of the time.
    Curve  show, process, leave;
};
const Motion & motion(HudMotion m);

}  // namespace cex::hud
