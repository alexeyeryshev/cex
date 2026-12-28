// The events of the calendar: the name of a meeting that is now, a reminder before the next one, and the lines of the menu.
//
//     watch = watch_calendar([this](std::vector<CalendarEvent> events) { events_ = std::move(events); });
//     if (const auto * e = event_at(events_, now_ms())) title = e->title;
#pragma once
#include "../base/signal.hpp"

#include <span>

namespace cex {

struct CalendarEvent {
    std::string id, title, url, location;
    int64_t     start_ms = 0, end_ms = 0;
    bool        all_day = false, free = false, cancelled = false, declined = false;
    bool        operator==(const CalendarEvent &) const = default;
};
using CalendarEvents = std::span<const CalendarEvent>;

// The event that a recording at this time belongs to, or null.
const CalendarEvent * event_at(CalendarEvents events, int64_t now_ms);
// The event that starts in the next five minutes or started in the last five minutes, or null.
const CalendarEvent * event_to_announce(CalendarEvents events, int64_t now_ms, std::span<const std::string> dismissed = {});
// The time when `event_to_announce` or its `start_label` changes. INT64_MAX if there is no more event.
int64_t next_announcement(CalendarEvents events, int64_t now_ms, std::span<const std::string> dismissed = {});
// The next events for the menu, at most twelve hours ahead.
std::vector<CalendarEvent> upcoming_events(CalendarEvents events, int64_t now_ms, size_t count = 3);
std::string                start_label(int64_t start_ms, int64_t now_ms);  // "now", "in <1m", "in 5m", "in 1h 30m".
std::string                call_link(const CalendarEvent & event);         // Only an http(s) address. Empty if there is none.

// Reads the events of the next day and a half, now and after each change, until the subscription ends. It never asks for
// the permission. Main thread only.
[[nodiscard]] Subscription watch_calendar(Fn<void(std::vector<CalendarEvent>)> changed);

}  // namespace cex
