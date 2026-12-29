// Speech and pauses in 16 kHz mono audio.
#pragma once
#include "../base/core.hpp"
#include "loudness.hpp"

#include <array>
#include <span>

namespace cex {

struct Level {
    float peak = 0, rms = 0;
};
Level level_of(std::span<const float> samples);  // Without the DC part.

// The samples from the first to the last sound of speech. Empty if nobody speaks: key clicks and the noise of the room
// are not speech.
struct SampleRange {
    size_t begin = 0, end = 0;
};
std::optional<SampleRange> speech_range(std::span<const float> pcm);
bool                       has_speech(std::span<const float> pcm);
// True if no word can start here, not even a soft one. `room`: the noise of the room, in dB. In a noisy room this is often false
// without a reason, so use it only where a wrong "false" costs little time.
bool                       is_silent(std::span<const float> pcm, float room);
inline constexpr float     kAudible = 10;  // dB above the room. The noise of most rooms goes up and down by about this much.
inline constexpr float     kSoft    = 4;   // The last words are often only some dB louder than the room, but they are longer than a tenth of a second.
// The usual level of a tenth of a second: the middle one of five levels. A click does not change it.
float                      middle_of(std::array<float, 5> levels);

// Cuts finished audio into parts of at most `window` samples (two seconds or more), at quiet places. No part is much shorter
// than half a window, because a model can miss the words of a short part.
std::vector<std::span<const float>> split_audio(std::span<const float> pcm, size_t window);

// Cuts a recording at its pauses while it grows.
//
//     for (const size_t cut : cutter.add(pcm)) ...   // The position of a cut, from the start of the recording.
class PauseCutter {
  public:
    // A part has at least `shortest_ms`, and then a pause of `pause_ms` ends it. A longer part needs a shorter pause: from
    // `fall_ms` to `long_ms`, the length of the pause falls to `short_pause_ms`.
    struct Rules {
        int64_t shortest_ms, pause_ms, fall_ms, long_ms, short_pause_ms;
    };
    static constexpr Rules kDictation{ 12'000, 650, 12'000, 24'000, 200 }, kMeeting{ 3'000, 600, 7'999, 8'000, 480 };

    explicit PauseCutter(const Rules & rules) : rules_(rules) {}
    std::vector<size_t>  add(std::span<const float> pcm);
    void                 cut(size_t position) { begin_ = position; }  // The caller made this cut.
    [[nodiscard]] size_t silence() const;                             // Samples after the last speech. 0 if this part has no speech yet.
    [[nodiscard]] const Loudness & loudness() const { return loudness_; }

  private:
    bool               is_speech(float level);
    Rules              rules_;
    std::vector<float> frame_;  // Samples that do not fill a frame yet.
    std::vector<float> pause_;  // The level of each frame after the last speech.
    size_t             position_ = 0, begin_ = 0, loud_frames_ = 0;
    bool               heard_ = false;
    Loudness           loudness_{ 160'000 };  // Ten seconds.
};

}  // namespace cex
