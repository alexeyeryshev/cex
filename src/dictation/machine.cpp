#include "machine.hpp"

#include <algorithm>

namespace cex {
namespace {
constexpr auto  kShortestHold = 180ms;  // Somebody only touched the key.
constexpr auto  kTail = 160ms, kLongestTail = 420ms;
constexpr auto  kPatience  = 30s;
constexpr auto  kErrorTime = 1400ms;
constexpr float kSilence   = 0.002f;  // A closed or broken microphone.

using Samples = std::chrono::duration<int64_t, std::ratio<1, 16'000>>;
}  // namespace

using Order = Machine::Order;
using enum Machine::Phase;

Order Machine::start(bool hands_free, Time now) {
    if (take_.phase == tail) {  // The recording goes on.
        take_.phase = listening;
        pause_      = {};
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
    // The last word is complete if the user was quiet before the release.
    take_.phase = tail;
    speech_     = {};
    due_        = now + (pause_ < 60ms ? kTail : std::max<std::chrono::nanoseconds>(kTail - pause_, pause_ < 120ms ? 80ms : 50ms));
    return Order::prepare;
}

Order Machine::hear(const AudioBlock & b, Time now) {
    const std::chrono::nanoseconds time = Samples(b.pcm.size());
    take_.heard |= b.speech;
    peak_ = std::max(peak_, b.peak);
    if (take_.listening()) pause_ = b.quiet && !b.speech && take_.heard ? pause_ + time : 0ns;
    if (take_.phase != tail) return Order::none;
    if (!b.quiet) due_ = std::max(due_, released_ + kTail);
    // One block can be the sound of the key. Two blocks give the time to hear a third one.
    const auto before = std::exchange(speech_, b.speech ? speech_ + time : 0ns);
    if (speech_ >= 40ms) due_ = std::max(due_, std::min(now + (speech_ < 60ms ? 30ms : 100ms), released_ + kLongestTail));
    // The last word ended after the release. The rest of the tail is time for the model.
    return before > speech_ ? Order::prepare : Order::none;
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

std::optional<Machine::Time> Machine::deadline() const { return take_.listening() || (!take_.active() && error_.empty()) ? std::nullopt : std::optional(due_); }

Order Machine::tick(Time now) {
    if (const auto end = deadline(); !end || now < *end) return Order::none;
    if (take_.phase == tail) return finish(now);
    if (take_.active()) return fail("Transcription timed out", now);
    done();
    return Order::none;
}

}  // namespace cex
