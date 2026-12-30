#include "seen.hpp"

#include "../base/files.hpp"

#include <algorithm>

namespace cex {
namespace {

constexpr size_t  kMost  = 64;
constexpr int64_t kAgain = 3'600'000;  // The page shows only the day, so a call in the same hour needs no write.

}  // namespace

const std::vector<SeenCall> & SeenCalls::list() {
    if (calls_) return *calls_;
    calls_ = from_json<std::vector<SeenCall>>(read_file(path_, 1 << 20).value_or("")).value_or(std::vector<SeenCall>{});
    std::ranges::stable_sort(*calls_, std::greater{}, &SeenCall::last_seen_ms);
    return *calls_;
}

void SeenCalls::note(const Call & call, int64_t now) {
    const auto & known = list();
    if (const auto it = std::ranges::find(known, call.key, &SeenCall::key); it != known.end() && it->label == call.label && now - it->last_seen_ms < kAgain) return;
    std::erase_if(*calls_, [&](const SeenCall & c) { return c.key == call.key; });
    calls_->insert(calls_->begin(), { call.key, call.label, now });
    if (calls_->size() > kMost) calls_->resize(kMost);
    (void)write_file(path_, to_json(*calls_) + '\n');
}

std::vector<CallRule> call_rules(const Settings & s, std::span<const SeenCall> seen) {
    std::vector<CallRule> out;
    const auto            add = [&](const Call & call, int64_t seen_ms = 0) {
        if (!std::ranges::contains(out, call.key, &CallRule::key)) out.push_back({ call.key, call.label, policy_of(s, call), seen_ms, call.can_always_record() });
    };
    for (const SeenCall & c : seen) add(call_of_app(c.key).value_or(Call{ .key = c.key, .label = c.label, .browser = "a browser", .known = c.key != c.label }), c.last_seen_ms);
    for (const std::string_view usual : { kSlackKey, std::string_view("us.zoom.xos") }) add(*call_of_app(usual));
    for (const MeetingApp & a : s.meetings_providers)
        if (rule_of(s, kBrowserCalls) != &a) add({ .key = a.key, .label = a.label });
    add({ .key = std::string(kBrowserCalls), .label = std::string(kBrowserCalls) });
    return out;
}

}  // namespace cex
