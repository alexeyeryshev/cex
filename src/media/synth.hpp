// The samples of the cues: 48 kHz, mono, for the volume 1.
#pragma once
#include "media.hpp"

#include <span>

namespace cex {

using Clip = std::vector<float>;
inline constexpr double kClipRate = 48'000;

// The styles `taptic`, `felt`, `drop`, `whisper`, and `subtle` are formulas. The other styles are files in resources/sounds.
// The result is empty if the style has no sound for the cue.
Clip cue_clip(Sound style, Cue cue);

// Plays clips, one at a time. The implementation for macOS is in speaker.cpp.
class Speaker : NoCopy {
  public:
    virtual ~Speaker() = default;
    virtual void open()                                              = 0;  // The next clip then starts without a delay.
    virtual void play(std::shared_ptr<const Clip> clip, float volume) = 0;  // Replaces the clip that plays now.
    virtual void close()                                             = 0;
};
std::unique_ptr<Speaker> system_speaker();

}  // namespace cex
