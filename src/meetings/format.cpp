#include "format.hpp"

#include <algorithm>
#include <chrono>
#include <ctime>
#include <iterator>
#include <ranges>

namespace cex {
namespace {

using namespace std::chrono;

// The sentence continues after these words, so a period after them is wrong.
constexpr std::string_view kConnectors[] = {
    "the",   "a",     "an",      "this",   "these",  "those",   "my",     "your",  "our",  "their", "its",  "because", "and",  "but",     "or",       "if",     "when",  "while",
    "that",  "which", "to",      "for",    "with",   "in",      "into",   "onto",  "from", "by",    "about", "over",   "under", "between", "through",  "during", "before", "after",
    "on",    "at",    "of",      "so",     "as",     "than",    "whether", "although", "though", "since", "until", "unless", "where",
};
// These words keep their capital in the middle of a sentence.
constexpr std::string_view kProperNames[] = {
    "Monday",  "Tuesday", "Wednesday", "Thursday", "Friday",   "Saturday", "Sunday", "January", "February", "March",    "April", "May", "June",  "July",    "August",
    "September", "October", "November", "December", "Hex",     "Cex",      "Blood",  "Parakeet", "Mac",      "Linux",    "Windows", "Slack", "Zoom",
};
constexpr std::string_view kOpening = "([{", kClosing = ",.?!;:)]}";

constexpr bool capital(char c) { return c >= 'A' && c <= 'Z'; }

bool keeps_capital(std::string_view word) {
    if (word == "I" || word.starts_with("I'") || word.starts_with("I’")) return true;
    while (!word.empty() && kClosing.contains(word.back())) word.remove_suffix(1);
    return word.empty() || std::ranges::any_of(word.substr(1), capital) || std::ranges::contains(kProperNames, word);
}

// The model writes each line as a full sentence. After a short pause, the next line continues the sentence.
void append_line(std::string & text, std::string_view next, int64_t gap_ms) {
    if (next.empty()) return;
    char first = next[0];
    if (gap_ms < 500 && !std::string_view(")]}").contains(text.back())) {
        bool continues = !std::string_view(".?!").contains(text.back());
        if (text.back() == '.') {
            const auto word = std::string_view(text).substr(text.rfind(' ') + 1);
            continues       = std::ranges::contains(kConnectors, lower_ascii(word.substr(0, word.size() - 1)));
            if (continues) text.pop_back();
        }
        if (continues && capital(first) && !keeps_capital(next.substr(0, next.find_first_of(" \t")))) first = lower_ascii(first);
    }
    if (!kOpening.contains(text.back()) && !kClosing.contains(first)) text += ' ';
    text += first;
    text += next.substr(1);
}

local_seconds local_time(int64_t ms, int64_t utc_offset) { return local_seconds{ seconds{ ms / 1000 + utc_offset } }; }

std::string cue_time(int64_t ms, char separator) {
    return std::format("{:02}:{:02}:{:02}{}{:03}", ms / 3'600'000, ms / 60'000 % 60, ms / 1000 % 60, separator, ms % 1000);
}
std::string cue_span(const MeetingTurn & t, char separator) {
    return std::format("{} --> {}", cue_time(t.start_ms, separator), cue_time(t.end_ms > t.start_ms ? t.end_ms : t.start_ms + 1000, separator));
}

}  // namespace

std::string meeting_time(int64_t ms) {
    const int64_t s = ms / 1000;
    return s < 3600 ? std::format("{:02}:{:02}", s / 60, s % 60) : std::format("{}:{:02}:{:02}", s / 3600, s / 60 % 60, s % 60);
}

std::optional<int64_t> parse_meeting_time(std::string_view text) {
    const auto parts = split(trim(text), ':');
    int64_t    total = 0;
    if (parts.size() > 3) return {};
    for (const auto & [i, part] : std::views::zip(std::views::iota(0), parts)) {
        const auto v = parse_number<uint32_t>(part);
        if (!v || *v > (i ? 59 : 1'000'000)) return {};
        total = total * 60 + *v;
    }
    return total * 1000;
}

int64_t local_utc_offset(int64_t ms) {
    const time_t t = ms / 1000;
    tm           local{};
    return ::localtime_r(&t, &local) ? local.tm_gmtoff : 0;
}

std::string clock_label(int64_t ms, int64_t utc_offset) {
    const auto      time = local_time(ms, utc_offset);
    const hh_mm_ss  day(time - floor<days>(time));
    const auto      h = day.hours().count();
    return std::format("{}:{:02} {}", h % 12 ? h % 12 : 12, day.minutes().count(), h < 12 ? "AM" : "PM");
}

std::string date_label(int64_t ms, int64_t utc_offset) {
    const year_month_day d(floor<days>(local_time(ms, utc_offset)));
    return std::format("{}-{:02}-{:02}", static_cast<int>(d.year()), static_cast<unsigned>(d.month()), static_cast<unsigned>(d.day()));
}

std::string day_label(const Meeting & m, int64_t now) {
    const auto then  = m.utc_offset();
    const auto today = floor<days>(local_time(now, local_utc_offset(now))), day = floor<days>(local_time(m.created_at_ms, then));
    return day == today ? "Today" : day == today - days{ 1 } ? "Yesterday" : date_label(m.created_at_ms, then);
}

std::string standard_title(std::string_view app, int64_t created_at_ms, int64_t utc_offset) {
    return std::format("{} — {}", trim(app).empty() ? "Meeting" : std::format("{} call", trim(app)), clock_label(created_at_ms, utc_offset));
}

std::vector<MeetingTurn> meeting_turns(const Meeting & m, std::span<const MeetingLine> lines, size_t max_words) {
    std::vector<MeetingTurn> turns;
    size_t                   words = 0;
    for (const auto & line : lines) {
        const auto   text = trim(line.text);
        const size_t more = count_words(text);
        MeetingTurn * last = turns.empty() ? nullptr : &turns.back();
        const int64_t gap  = last ? std::max<int64_t>(0, line.start_ms - last->end_ms) : 0;
        if (last && last->track == line.track && last->speaker == line.speaker && gap <= 3000 && words + more <= max_words) {
            append_line(last->text, text, gap);
            last->end_ms = std::max(last->end_ms, line.end_ms);
            words += more;
        } else if (!text.empty()) {
            turns.push_back({ line.track, line.speaker, m.label(line), line.start_ms, std::max(line.start_ms, line.end_ms), std::string(text), gap >= 30'000 ? gap : 0 });
            words = more;
        }
    }
    return turns;
}

std::vector<MeetingLine> lines_between(std::span<const MeetingLine> lines, std::optional<int64_t> from, std::optional<int64_t> to) {
    return lines | std::views::filter([&](const MeetingLine & l) { return (!from || l.end_ms > *from || l.start_ms >= *from) && (!to || l.start_ms < *to); })
         | std::ranges::to<std::vector>();
}

std::string meeting_document(const Meeting & meeting, std::span<const MeetingLine> lines, bool names) {
    Meeting m = meeting;
    if (!names) m.speakers.clear();
    const auto  title = m.shown_title();
    const auto  zone  = m.utc_offset();
    std::string out   = std::format("# {}\n\n- **Date:** {}, {}\n", title, date_label(m.created_at_ms, zone), clock_label(m.created_at_ms, zone));
    const auto  item  = [&](std::string_view name, std::string_view value) {
        if (!value.empty()) out += std::format("- **{}:** {}\n", name, value);
    };
    if (m.duration_ms) item("Duration", meeting_time(*m.duration_ms));
    item("App", trim(m.app));
    if (m.calendar) {
        if (const auto t = trim(m.calendar->title); t != title) item("Calendar", t);
        auto people = m.calendar->attendees | std::views::transform(trim) | std::ranges::to<std::vector>();
        std::erase(people, "");
        item("Attendees", join(people, ", "));
    }
    if (const auto summary = m.notes ? trim(m.notes->summary) : ""; !summary.empty()) out += std::format("\n## Summary\n\n{}\n", summary);
    out += "\n## Transcript\n\n";
    const auto turns = meeting_turns(m, lines);
    for (const auto & t : turns) {
        if (t.pause_ms) out += std::format("[pause {}s]\n\n", t.pause_ms / 1000);
        out += std::format("**{}** · {}\n{}\n\n", t.label, meeting_time(t.start_ms), t.text);
    }
    return turns.empty() ? out + "_No speech was transcribed._\n" : out;
}

std::string meeting_srt(const Meeting & m, std::span<const MeetingLine> lines) {
    std::string out;
    const auto  turns = meeting_turns(m, lines);
    for (const auto & [i, t] : std::views::zip(std::views::iota(1), turns)) out += std::format("{}{}\n{}\n{}: {}\n", i > 1 ? "\n" : "", i, cue_span(t, ','), t.label, t.text);
    return out;
}

std::string meeting_vtt(const Meeting & m, std::span<const MeetingLine> lines) {
    std::string out = "WEBVTT\n";
    for (const auto & t : meeting_turns(m, lines)) out += std::format("\n{}\n<v {}>{}\n", cue_span(t, '.'), t.label, t.text);
    return out;
}

std::string agent_prompt(const Meeting & m) {
    return std::format("Read local meeting \"{}\"{} with `cex --meetings show {}` or search it with `cex --meetings search \"<topic>\" --meeting {}`.", m.shown_title(),
                       m.in_progress ? " (recording in progress — re-run to read new lines)" : "", m.id, m.id);
}

}  // namespace cex
