#include "calendar.hpp"

#include "../base/text.hpp"

#include <algorithm>
#include <ranges>

namespace cex {
namespace {

constexpr int64_t kMinute = 60'000, kGrace = 5 * kMinute, kMenuAhead = 12 * 60 * kMinute;

bool is_meeting(const CalendarEvent & e) { return !e.all_day && !e.free && !e.cancelled && !e.declined && !trim(e.title).empty(); }
bool can_announce(const CalendarEvent & e, int64_t now, std::span<const std::string> dismissed) {
    return is_meeting(e) && now < e.end_ms && now <= e.start_ms + kGrace && !std::ranges::contains(dismissed, e.id);
}

}  // namespace

const CalendarEvent * event_at(CalendarEvents events, int64_t now) {
    const CalendarEvent *    best = nullptr;
    std::pair<bool, int64_t> best_rank;  // An event that runs now, then the event with the nearest start.
    for (const CalendarEvent & e : events) {
        if (!is_meeting(e) || now < e.start_ms - kGrace || now > e.end_ms + kGrace) continue;
        const std::pair rank{ now < e.start_ms || now >= e.end_ms, std::abs(now - e.start_ms) };
        if (!best || rank < best_rank) best = &e, best_rank = rank;
    }
    return best;
}

const CalendarEvent * event_to_announce(CalendarEvents events, int64_t now, std::span<const std::string> dismissed) {
    const CalendarEvent * best = nullptr;
    for (const CalendarEvent & e : events)
        if (can_announce(e, now, dismissed) && now >= e.start_ms - kGrace && (!best || e.start_ms < best->start_ms)) best = &e;
    return best;
}

int64_t next_announcement(CalendarEvents events, int64_t now, std::span<const std::string> dismissed) {
    int64_t next = INT64_MAX;
    for (const CalendarEvent & e : events) {
        if (!can_announce(e, now, dismissed)) continue;
        const int64_t left = e.start_ms - now;
        if (left > kGrace) next = std::min(next, e.start_ms - kGrace);
        else if (left > 0) next = std::min(next, left < kMinute ? e.start_ms : e.start_ms - left / kMinute * kMinute + 1);
        else next = std::min(next, std::min(e.end_ms, e.start_ms + kGrace + 1));
    }
    return next;
}

std::vector<CalendarEvent> upcoming_events(CalendarEvents events, int64_t now, size_t count) {
    std::vector<CalendarEvent> out;
    for (const CalendarEvent & e : events)
        if (!e.all_day && !e.cancelled && !e.declined && e.end_ms > now && e.start_ms - now <= kMenuAhead) out.push_back(e);
    std::ranges::stable_sort(out, {}, &CalendarEvent::start_ms);
    if (out.size() > count) out.resize(count);
    return out;
}

std::string start_label(int64_t start, int64_t now) {
    if (start <= now) return "now";
    const int64_t minutes = (start - now) / kMinute, hours = minutes / 60;
    if (!minutes) return "in <1m";
    if (!hours) return std::format("in {}m", minutes);
    return minutes % 60 ? std::format("in {}h {}m", hours, minutes % 60) : std::format("in {}h", hours);
}

}  // namespace cex
