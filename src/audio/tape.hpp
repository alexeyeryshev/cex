// Carries audio from the audio thread of a device to the main thread.
//
// The audio thread writes into a ring of about two seconds. It never waits, locks, or allocates, and it overwrites the
// oldest audio. Thus an open microphone needs no other thread, and a recording can begin with the sound of the last second.
// The main thread wakes up after each 20 ms of audio, and only while `wake(true)`.
#pragma once
#include "../base/clock.hpp"
#include "../base/core.hpp"

#include <atomic>
#include <span>

struct dispatch_source_s;

namespace cex {

class Tape : NoCopy {
  public:
    // `ready` runs on the main thread. It can run one more time after the destructor started on another thread.
    Tape(double rate, Fn<void()> ready);
    ~Tape();

    void write(std::span<const float> samples);  // Audio thread only.

    [[nodiscard]] double   rate() const { return rate_; }
    [[nodiscard]] uint64_t end() const { return end_.load(std::memory_order_acquire); }  // The position after the last sample.
    [[nodiscard]] Clock::time_point last_write() const { return Clock::time_point(Clock::duration(last_write_.load(std::memory_order_relaxed))); }
    void                   wake(bool on) { wake_.store(on, std::memory_order_relaxed); }
    // Returns the samples between two positions. The oldest ones are missing if the audio thread overwrote them.
    [[nodiscard]] std::vector<float> read(uint64_t from, uint64_t to) const;

  private:
    const double                    rate_;
    std::vector<std::atomic<float>> ring_;  // The size is a power of two.
    std::atomic<uint64_t>           end_{ 0 };
    std::atomic<Clock::rep>         last_write_{ Clock::now().time_since_epoch().count() };
    std::atomic<bool>               wake_{ false };
    uint64_t                        next_wake_ = 0;  // Audio thread only.
    dispatch_source_s *             ready_;
};

}  // namespace cex
