#include "detector.hpp"

#include <algorithm>

namespace cex {
namespace {

constexpr auto kStable = 2s, kStablePage = 20s;  // Shorter use of the microphone is not a call.
constexpr auto kDropout = 2s;                    // A call app can lose the microphone for a moment.
constexpr auto kOffer = 20s, kQuiet = 60s;
constexpr auto kEnded = 3s, kStop = 30s;         // The end of a call, and then the time to keep the recording.
constexpr auto kSleep = 10s;                     // An update that is so late means that the Mac slept.

// An unknown page and Slack also use the microphone for short voice notes.
Clock::duration stable_time(const Call & c) { return !c.known || c.key == kSlackKey ? kStablePage : kStable; }

}  // namespace

CallDetector::Action CallDetector::update(std::span<const Call> calls, const Settings & s, bool recording, Time now) {
    if (!s.meetings_enabled) return *this = {}, Action::none;
    const auto due   = deadline();
    const bool slept = due && now > *due + kSleep;
    return recording ? watch(calls, s, slept, now) : look(calls, s, slept, now);
}

std::optional<CallDetector::Time> CallDetector::deadline() const {
    if (ended_) return ended_->stop_at;
    if (watched_) return watched_->away && !watched_->keep ? MaybeTime(*watched_->away + kEnded) : std::nullopt;
    if (offer_) {
        const Time gone = offer_->away ? *offer_->away + kDropout : Time::max(), late = offer_->held ? Time::max() : offer_->until;
        return offer_->away || !offer_->held ? MaybeTime(std::min(gone, late)) : std::nullopt;
    }
    return candidate_.call.key.empty() || candidate_.away ? std::nullopt : MaybeTime(candidate_.since + stable_time(candidate_.call));
}

// During a recording: did the call end?
CallDetector::Action CallDetector::watch(std::span<const Call> calls, const Settings & s, bool slept, Time now) {
    if (!watched_) return Action::none;
    Watched & w = *watched_;
    // A browser can show another page during its call.
    if (std::ranges::any_of(calls, [&](const Call & c) { return c.key == w.call.key || (!c.known && !w.call.browser.empty() && c.browser == w.call.browser); })) {
        w.seen = true, w.keep = false;
        w.away.reset();
        ended_.reset();
        return Action::none;
    }
    if (!w.seen) return Action::none;
    if (ended_) {
        const bool stop = s.meetings_stop_on_end && ended_->stop_at && now >= *ended_->stop_at;
        if (stop || !s.meetings_stop_on_end) ended_->stop_at.reset();
        return stop ? Action::stop : Action::none;
    }
    if (!w.away || slept) w.away = now;
    if (!w.keep && now >= *w.away + kEnded) ended_ = { w.call.label, s.meetings_stop_on_end ? MaybeTime(now + kStop) : std::nullopt };
    return Action::none;
}

// Without a recording: is there a new call?
CallDetector::Action CallDetector::look(std::span<const Call> calls, const Settings & s, bool slept, Time now) {
    const auto find = [&](std::string_view key) { return std::ranges::find(calls, key, &Call::key); };
    // Follows if an app uses the microphone. True if it does not use it for a longer time.
    const auto left = [&](MaybeTime & away, bool here, Clock::duration time) {
        const bool gone = away && now >= *away + time;
        if (here) away.reset();
        else if (!away) away = now;
        return gone;
    };
    if (quiet_ && left(quiet_->away, find(quiet_->key) != calls.end(), kQuiet)) quiet_.reset();
    if (offer_) {
        const auto it = find(offer_->call.key);
        if (it != calls.end()) offer_->call = *it;  // The title of a page can come later.
        if (left(offer_->away, it != calls.end(), kDropout)) offer_.reset(), candidate_ = {};
        else if (!offer_->held && now >= offer_->until) dismiss_offer();
        if (offer_) return Action::none;
    }

    const auto next = std::ranges::find_if(calls, [&](const Call & c) { return !(quiet_ && quiet_->key == c.key) && policy_of(s, c.key) != MeetingPolicy::never_offer; });
    const bool here = next != calls.end() && next->key == candidate_.call.key;
    if (next == calls.end()) return left(candidate_.away, false, kDropout), Action::none;
    if (left(candidate_.away, here, kDropout) || !here || slept) candidate_ = { *next, now, {} };
    candidate_.call = *next;
    if (now < candidate_.since + stable_time(*next)) return Action::none;
    if (policy_of(s, next->key) == MeetingPolicy::ask) return offer_ = Offer{ *next, now + kOffer, {} }, Action::none;
    candidate_.since = now;  // If the recorder is busy, the action comes again.
    return Action::record;
}

void CallDetector::dismiss_offer() {
    if (offer_) quiet_ = { offer_->call.key, offer_->away };
    offer_.reset();
}
void CallDetector::hold_offer(bool on, Time now) {
    if (!offer_ || std::exchange(offer_->held, on) == on) return;
    if (!on && now >= offer_->until) offer_->until = now + kOffer;
}
void CallDetector::started(const std::optional<Call> & call) {
    dismiss_offer();
    ended_.reset();
    candidate_ = {};
    watched_.reset();
    if (call) watched_ = { .call = *call };
}
void CallDetector::stopped(Time now) {
    if (watched_) quiet_ = { watched_->call.key, watched_->seen ? watched_->away : now };
    watched_.reset();
    ended_.reset();
}
void CallDetector::keep_recording() {
    if (watched_) watched_->keep = true;
    ended_.reset();
}

}  // namespace cex
