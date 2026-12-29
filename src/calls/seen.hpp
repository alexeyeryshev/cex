// The apps and the websites that the user had a call in, for the rules in the settings.
//
//     SeenCalls seen(data_path("seen-calls.json"));
//     seen.note(call, now_ms());
//     for (const CallRule & r : call_rules(settings, seen.list())) row(r.label, r.policy);
//
// Hex 3 writes the same file. Main thread only.
#pragma once
#include "catalog.hpp"

namespace cex {

struct SeenCall {
    std::string key, label;  // See `Call`.
    int64_t     last_seen_ms = 0;
    bool        operator==(const SeenCall &) const = default;
};
template <> inline constexpr auto kFields<SeenCall> = std::tuple{ Field{ "key", &SeenCall::key }, Field{ "label", &SeenCall::label }, Field{ "last_seen_ms", &SeenCall::last_seen_ms } };

class SeenCalls {
  public:
    explicit SeenCalls(std::string path) : path_(std::move(path)) {}
    void                          note(const Call & call, int64_t now_ms);
    const std::vector<SeenCall> & list();  // The last one first.

  private:
    std::string                          path_;
    std::optional<std::vector<SeenCall>> calls_;  // Without a value until the first use.
};

// A row of the settings.
struct CallRule {
    std::string   key, label;
    MeetingPolicy policy  = MeetingPolicy::ask;
    int64_t       seen_ms = 0;     // 0: no call yet.
    bool          always  = true;  // The user can choose "Always record".
};
// The calls that Cex saw, then the usual services and the other saved rules, and at the end the rule for all browsers.
std::vector<CallRule> call_rules(const Settings & s, std::span<const SeenCall> seen);

}  // namespace cex
