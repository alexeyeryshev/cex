// Decides when to offer a recording, when to start one, and when a call ended.
//
// The detector is a pure state machine. It reads no clock, and it needs no regular call: the owner calls `update` after
// each change of the calls and after each function below, and again at `deadline()`. Without a call, there is no deadline.
//
//     const auto action = detector.update(calls, settings, recording, Clock::now());
//     if (action == CallDetector::Action::record) record(detector.candidate());
//     if (detector.offer()) show(*detector.offer());
//     timer = wake_at(detector.deadline());
#pragma once
#include "../base/clock.hpp"
#include "catalog.hpp"

namespace cex {

class CallDetector {
  public:
    using Time = Clock::time_point;
    // `record`: the candidate has the rule "always record". `stop`: the call ended, and nobody wants to keep the recording.
    enum class Action : uint8_t { none, record, stop };

    // `calls` use the microphone now, the most important one first.
    Action                              update(std::span<const Call> calls, const Settings & s, bool recording, Time now);
    [[nodiscard]] std::optional<Time>   deadline() const;
    [[nodiscard]] const Call &          candidate() const { return candidate_.call; }

    // The question for the user: record this call? It ends after 20 seconds, or when the call ends.
    [[nodiscard]] const Call * offer() const { return offer_ ? &offer_->call : nullptr; }
    void                       dismiss_offer();  // No new offer until the app does not use the microphone for a minute.
    void                       hold_offer(bool on, Time now);  // The user reads the rules, so the time does not run.

    // A recording began, perhaps without a call. It ended.
    void started(const std::optional<Call> & call);
    void stopped(Time now);
    // The recorded call ended, but the recording runs.
    struct Ended {
        std::string         label;
        std::optional<Time> stop_at;  // The recording stops by itself.
    };
    [[nodiscard]] const std::optional<Ended> & ended() const { return ended_; }
    void                                       keep_recording();

  private:
    using MaybeTime = std::optional<Time>;  // For `away`: the app does not use the microphone from this time.
    struct Candidate {
        Call      call;
        Time      since;
        MaybeTime away;
    };
    struct Offer {
        Call      call;
        Time      until;
        MaybeTime away;
        bool      held = false;
    };
    struct Quiet {
        std::string key;
        MaybeTime   away;
    };
    struct Watched {
        Call      call;
        bool      seen = false, keep = false;
        MaybeTime away;
    };
    Action watch(std::span<const Call> calls, const Settings & s, bool slept, Time now);
    Action look(std::span<const Call> calls, const Settings & s, bool slept, Time now);

    Candidate              candidate_;
    std::optional<Offer>   offer_;
    std::optional<Quiet>   quiet_;
    std::optional<Watched> watched_;
    std::optional<Ended>   ended_;
};

}  // namespace cex
