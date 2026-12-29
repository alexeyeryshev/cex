// The times that a person or a program writes for a search.
//
//     parse_time("3d", now_ms(), { .local = true });                        // Three days ago.
//     parse_time("2026-12-28", now_ms(), { .local = true, .end = true });   // The end of this day in the time of this Mac.
//
// Also "90m", "36h", "2w", "now", "today", "yesterday", "2026-12-28 15:04", "2026-12-28T15:04:05+01:00", seconds since 1970
// with ten digits, and milliseconds since 1970.
#pragma once
#include <cstdint>
#include <optional>
#include <string_view>

namespace cex {

struct TimeRules {
    bool local = false;  // A time without an offset is a time of this Mac. Else it is a time in UTC.
    bool end   = false;  // A day means its end, for "until".
};
std::optional<int64_t> parse_time(std::string_view text, int64_t now_ms, TimeRules rules);

}  // namespace cex
