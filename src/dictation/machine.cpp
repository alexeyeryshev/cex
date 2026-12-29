#include "machine.hpp"

#include <algorithm>

namespace cex {
namespace {
constexpr auto  kShortestHold = 180ms;  // Somebody only touched the key.
constexpr auto  kTail = 160ms, kShortestTail = 50ms, kLongestTail = 420ms;
constexpr auto  kWordEnd   = 120ms;  // After so much silence, the last word is complete.
constexpr auto  kPatience  = 30s;
constexpr auto  kErrorTime = 1400ms;
constexpr float kSilence   = 0.0002f;  // A closed or broken microphone.

using Samples = std::chrono::duration<int64_t, std::ratio<1, 16'000>>;
}  // namespace

using Order = Machine::Order;
using enum Machine::Phase;

Order Machine::start(bool hands_free, Time now) {
    if (take_.phase == tail) {  // The recording goes on.
        take_.phase = listening, take_.hands_free = hands_free, take_.resumed = true;
        pause_ = silence_ = {};
        return Order::none;
    }
    if (take_.active()) return Order::none;
    *this    = {};
    take_    = { .phase = listening, .hands_free = hands_free };
    started_ = now;
    return Order::record;
}

Order Machine::stop(Time now, bool with_tail) {
    if (!take_.listening()) return Order::none;
    if (!take_.hands_free && now - started_ < kShortestHold) return done(), Order::drop;
    released_ = now;
    if (!with_tail) return finish(now);
    take_.phase = tail;
    due_        = now + kTail;
    end_after_silence(now);
    return Order::prepare;
}
void Machine::end_after_silence(Time now) {
    if (silence_ > 0ns) due_ = std::min(due_, std::max(now + kWordEnd - silence_, released_ + kShortestTail));
}

void Machine::hear(const AudioBlock & b, Time now) {
    const std::chrono::nanoseconds time = Samples(b.pcm.size());
    take_.heard |= b.speech;
    peak_   = std::max(peak_, b.peak);
    sound_  = b.quiet ? 0ns : sound_ + time;
    speech_ = b.speech ? speech_ + time : 0ns;
    // A short sound is the click of a key. It does not end a pause. But if it goes on, it can be a word.
    const bool click = sound_ < 60ms;
    if (take_.listening()) pause_ = click && take_.heard ? pause_ + (b.quiet ? time : 0ns) : 0ns;
    silence_ = b.silent && take_.heard ? std::max<std::chrono::nanoseconds>(silence_ + time, 60ms) : 0ns;  // `silent` comes 60 ms after the last sound.
    if (take_.phase != tail) return;
    b.silent ? end_after_silence(now) : void(due_ = std::max(due_, released_ + kTail));  // The end of a word can be soft.
    if (b.quiet) return;
    due_ = std::max(due_, click ? std::min(now + 25ms, released_ + kLongestTail) : released_ + kTail);
    if (speech_ >= 60ms) due_ = std::max(due_, std::min(now + 100ms, released_ + kLongestTail));
}

Order Machine::finish(Time now) {
    if (!take_.heard && peak_ < kSilence) return done(), Order::drop;
    take_.phase = finishing;
    due_        = now + kPatience + (now - started_);  // A slow model needs more time for a long recording.
    return Order::finish;
}

Order Machine::cancel() {
    const bool active = take_.active();
    done();
    return active ? Order::drop : Order::none;
}
Order Machine::fail(std::string message, Time now) {
    done();
    error_ = std::move(message);
    due_   = now + kErrorTime;
    return Order::fail;
}

void Machine::keep_recording() {
    if (take_.listening()) take_.hands_free = true;
}

std::optional<Machine::Time> Machine::deadline() const {
    return take_.listening() || due_ == Time::max() || (!take_.active() && error_.empty()) ? std::nullopt : std::optional(due_);
}

Order Machine::tick(Time now) {
    if (const auto end = deadline(); !end || now < *end) return Order::none;
    if (take_.phase == tail) return finish(now);
    if (take_.active()) return fail("Transcription timed out", now);
    done();
    return Order::none;
}

}  // namespace cex
