// The rules of one dictation: how long the recording goes on after the release of the key, when there is nothing to
// transcribe, and when to give up. The machine has no microphone, no model, and no clock, so a test plays a dictation in
// no time. `Dictation` does what the orders say.
//
//     idle ── start ──▶ listening ── stop ──▶ tail ── tick ──▶ finishing ── done ──▶ idle
//
// People release the key before the last word ends, so the recording has a tail. It ends after a short silence, and it grows
// while the user still speaks.
#pragma once
#include "../audio/microphone.hpp"
#include "../input/matcher.hpp"

namespace cex {

class Machine {
  public:
    using Time  = Clock::time_point;
    using Phase = Take::Phase;
    enum class Order : uint8_t {
        none,
        record,   // Start a recording.
        prepare,  // The recording is probably complete: transcribe the audio until now.
        finish,   // The recording is complete: transcribe it, and then call `done` or `fail`.
        drop,     // Throw the recording away.
        fail,     // Throw it away and show `error()`.
    };
    static constexpr auto kBefore = 240ms;  // The recording starts before the press of the key, because people speak early.

    [[nodiscard]] Order start(bool hands_free, Time now);
    [[nodiscard]] Order stop(Time now, bool tail = true);
    [[nodiscard]] Order cancel();
    [[nodiscard]] Order fail(std::string message, Time now);
    [[nodiscard]] Order tick(Time now);  // Call it at the time `deadline()`.
    void                hear(const AudioBlock & block, Time now);
    void                keep_recording();  // Hands-free from now on.
    void                done() { *this = {}; }
    void                wait() { due_ = Time::max(); }  // The next step has a time limit of its own.

    [[nodiscard]] std::optional<Time>      deadline() const;
    [[nodiscard]] const Take &             take() const { return take_; }
    [[nodiscard]] const std::string &      error() const { return error_; }  // Stays for a moment after the end.
    [[nodiscard]] Time                     started() const { return started_; }
    [[nodiscard]] Time                     released() const { return released_; }
    [[nodiscard]] std::chrono::nanoseconds pause() const { return pause_; }  // How long the user is quiet, after the first word.

  private:
    Order finish(Time now);
    void  end_after_silence(Time now);

    Take                     take_;
    std::string              error_;
    Time                     started_{}, released_{}, due_{};  // `due_`: the end of the tail, of our patience, or of the error.
    std::chrono::nanoseconds pause_{}, sound_{}, speech_{};    // How long the user is quiet, how long it is not quiet, and how long the user speaks.
    std::chrono::nanoseconds silence_{};                       // How long there is not even a soft sound, after the first word.
    float                    peak_ = 0;
};

}  // namespace cex
