// Decides when a dictation is real. A key press can also be the start of a shortcut for another app. So the start sound and
// the change of other audio wait until the user speaks, or until the user holds the key for some time.
//
//   gate = StartGate(now, { .hands_free = false, .modifiers_only = true, .room = 0.01f });
//   gate.hear(block.rms, block.speech, block.pcm.size(), now);   // For each audio block of the recording.
//   if (gate.take_sound(now)) sounds.play(Cue::start);           // After each block, and at the time `gate.next()`.
//   if (gate.take_other_audio(now)) guard.engage(settings->while_dictating_media);
//   if (gate.allows(Cue::cancel)) sounds.play(Cue::cancel);
#pragma once
#include "../base/clock.hpp"
#include "media.hpp"

#include <algorithm>

namespace cex {

class StartGate {
  public:
    struct Options {
        bool  hands_free     = false;  // The user does not hold a key.
        bool  modifiers_only = false;  // The shortcut has no other key.
        float room           = 0;      // The level (rms) before the key press.
    };
    StartGate() = default;  // Closed.
    StartGate(Clock::time_point now, const Options & o)
        : start_(now), sound_at_(now + (o.hands_free ? 0ms : o.modifiers_only ? 350ms : 40ms)), other_audio_at_(now + (o.hands_free ? 0ms : 1200ms)), room_(o.room), waits_for_speech_(o.modifiers_only) {}

    void hear(float rms, bool speech, size_t samples, Clock::time_point now) {
        if (now < start_ + 60ms) return;  // The microphone hears the key.
        // A key of a shortcut is louder than a quiet room, but it is not a voice.
        speech_samples_ = speech && rms > std::max(1.8f * room_, 0.007f) ? speech_samples_ + samples : 0;
        speaks_ |= speech_samples_ >= 640;  // 40 ms. A click is shorter.
    }
    // Each is true one time.
    bool take_sound(Clock::time_point now) { return take(sound_at_, now, waits_for_speech_ && speaks_) && (announced_ = true); }
    bool take_other_audio(Clock::time_point now) { return take(other_audio_at_, now, speaks_); }
    // The user does not hear the end of a dictation without a start sound.
    [[nodiscard]] bool allows(Cue cue) const { return announced_ || (cue != Cue::stop && cue != Cue::cancel); }
    [[nodiscard]] std::optional<Clock::time_point> next() const { return sound_at_ ? sound_at_ : other_audio_at_; }

  private:
    static bool take(std::optional<Clock::time_point> & at, Clock::time_point now, bool early) {
        if (!at || (now < *at && !early)) return false;
        return at.reset(), true;
    }
    Clock::time_point                start_{};
    std::optional<Clock::time_point> sound_at_, other_audio_at_;
    float                            room_             = 0;
    size_t                           speech_samples_   = 0;
    bool                             waits_for_speech_ = false, speaks_ = false, announced_ = false;
};

}  // namespace cex
