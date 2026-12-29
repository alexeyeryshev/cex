// Text for people and for other tools: times, turns, Markdown, and subtitles.
//
// All dates use the time zone of the meeting: `m.utc_offset()`.
#pragma once
#include "meeting.hpp"

namespace cex {

std::string            meeting_time(int64_t ms);                        // "01:05", "1:02:03".
std::optional<int64_t> parse_meeting_time(std::string_view text);       // The same forms, and seconds: "90".
int64_t                local_utc_offset(int64_t ms);                    // The offset of this Mac at a time, in seconds.
std::string            clock_label(int64_t ms, int64_t utc_offset);     // "3:04 PM"
std::string            date_label(int64_t ms, int64_t utc_offset);      // "2026-12-28"
std::string            day_label(int64_t ms, int64_t utc_offset, int64_t now);  // "Today", "Yesterday", or the date.
inline std::string     day_label(const Meeting & m, int64_t now) { return day_label(m.created_at_ms, m.utc_offset(), now); }
std::string            standard_title(std::string_view app, int64_t created_at_ms, int64_t utc_offset);  // "Zoom call — 3:04 PM"

// Lines of one person without a pause of more than 3 seconds.
struct MeetingTurn {
    MeetingTrack track = MeetingTrack::system;
    std::string  speaker, label;  // The id, and the text for the app: "You".
    int64_t      start_ms = 0, end_ms = 0;
    std::string  text;
    int64_t      pause_ms = 0;  // The silence before this turn, if it is 30 seconds or more.
};
// The joints between the lines get the right punctuation and capitals. A turn ends after `max_words`.
std::vector<MeetingTurn> meeting_turns(const Meeting & m, std::span<const MeetingLine> lines, size_t max_words = SIZE_MAX);
// The lines from `from` until `to`.
std::vector<MeetingLine> lines_between(std::span<const MeetingLine> lines, std::optional<int64_t> from, std::optional<int64_t> to);

// The Markdown of the exported file and of the copy command. Without `names`, every remote voice is "Them".
std::string meeting_document(const Meeting & m, std::span<const MeetingLine> lines, bool names = true);
std::string meeting_srt(const Meeting & m, std::span<const MeetingLine> lines);
std::string meeting_vtt(const Meeting & m, std::span<const MeetingLine> lines);
// Tells a coding agent how to read the meeting.
std::string agent_prompt(const Meeting & m);

}  // namespace cex
