// How loud the room and the voice are.
//
// Microphones differ: the same voice can be 40 dB quieter on another Mac. A rule with a fixed level then takes the voice for
// silence, and the words get lost. So the rules for speech and pauses compare each level with the room and with the voice.
//
//     Loudness loudness(5 * kSampleRate);
//     loudness.add(level, frame.size());
//     const bool speech = level > loudness.room() + 10;
#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <deque>
#include <span>

namespace cex {

inline constexpr float kNoSound = -120;  // Digital silence, in dB.

// The level of 16 kHz audio in dB, at least `kNoSound`. Low tones count less, because they are most of the noise of a room.
float loudness_of(std::span<const float> pcm);

// The levels of the last seconds.
class Loudness {
  public:
    explicit Loudness(size_t window) : window_(window) {}  // In samples.
    void add(float level, size_t samples);
    void clear();
    // A twentieth of the sound is quieter than `room`, and a twentieth is louder than `voice`. So a click changes nothing.
    // No room is louder than -41 dB: the quietest sound is then a voice without a pause.
    [[nodiscard]] float room() const { return std::min(level_at(total_ / 20), -41.f); }
    [[nodiscard]] float voice() const { return level_at(total_ * 19 / 20); }
    [[nodiscard]] bool  empty() const { return total_ == 0; }

  private:
    struct Part {
        uint32_t bin, samples;
    };
    [[nodiscard]] float level_at(size_t sample) const;

    size_t                    window_, total_ = 0;
    std::deque<Part>          parts_;
    std::array<uint32_t, 151> bins_{};  // The samples of each level, in steps of 1 dB.
};

}  // namespace cex
