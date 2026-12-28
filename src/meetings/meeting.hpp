// One meeting: its data, its lines, and the names that the app shows.
//
// A meeting is a folder with a manifest, the sound of two tracks, and a transcript. `library.hpp` reads and changes the
// folders, `recording.hpp` writes a new one, and `format.hpp` makes documents. A time in a meeting counts milliseconds
// from its start. The files have the format of Hex, so the names in `kNames` and `kFields` must not change.
#pragma once
#include "../base/fields.hpp"

#include <span>

namespace cex {

// The microphone hears the user. The system audio is everybody else.
enum class MeetingTrack : uint8_t { system, microphone };
template <> inline constexpr auto kNames<MeetingTrack> = names<MeetingTrack>({
    { MeetingTrack::system, "system" }, { MeetingTrack::microphone, "microphone" }, { MeetingTrack::microphone, "mic" },
});
inline constexpr MeetingTrack kMeetingTracks[] = { MeetingTrack::system, MeetingTrack::microphone };

enum class MeetingStatus : uint8_t { starting, recording, transcribing, complete, interrupted, failed };
template <> inline constexpr auto kNames<MeetingStatus> = names<MeetingStatus>({
    { MeetingStatus::starting, "starting" }, { MeetingStatus::recording, "recording" },     { MeetingStatus::transcribing, "transcribing" },
    { MeetingStatus::complete, "complete" }, { MeetingStatus::interrupted, "interrupted" }, { MeetingStatus::failed, "failed" },
});

// Where a title or a name comes from. A name replaces a name from the same source or from a source before it.
enum class TitleSource : uint8_t { standard, call, calendar, user };
template <> inline constexpr auto kNames<TitleSource> = names<TitleSource>({
    { TitleSource::standard, "default" }, { TitleSource::call, "call" }, { TitleSource::calendar, "calendar" }, { TitleSource::user, "user" },
});
enum class NameSource : uint8_t { call_app, calendar, user };
template <> inline constexpr auto kNames<NameSource> = names<NameSource>({
    { NameSource::call_app, "call_app" }, { NameSource::calendar, "calendar" }, { NameSource::user, "user" },
});

// The transcript in the folder. During a recording it grows and is in the order of the recognition.
enum class TranscriptKind : uint8_t { missing, rolling, finished };
template <> inline constexpr auto kNames<TranscriptKind> = names<TranscriptKind>({
    { TranscriptKind::missing, "missing" }, { TranscriptKind::rolling, "rolling" }, { TranscriptKind::finished, "final" },
});

struct MeetingLine {
    MeetingTrack track    = MeetingTrack::system;
    int64_t      start_ms = 0, end_ms = 0;
    std::string  text;
    std::string  speaker;  // The id of a `MeetingSpeaker`. Empty: the name is not known.
    bool         operator==(const MeetingLine &) const = default;
};
template <> inline constexpr auto kFields<MeetingLine> = std::tuple{
    Field{ "source", &MeetingLine::track }, Field{ "start_ms", &MeetingLine::start_ms }, Field{ "end_ms", &MeetingLine::end_ms },
    Field{ "text", &MeetingLine::text },    Sparse{ "speaker", &MeetingLine::speaker },
};
// The order of the lines: `std::ranges::stable_sort(lines, {}, by_time)`.
inline constexpr auto by_time = [](const MeetingLine & l) { return std::pair(l.start_ms, l.end_ms); };

// A person on the other side.
struct MeetingSpeaker {
    std::string id, name;  // The first id is "s1".
    NameSource  from = NameSource::user;
    bool        operator==(const MeetingSpeaker &) const = default;
};
template <> inline constexpr auto kFields<MeetingSpeaker> = std::tuple{ Field{ "id", &MeetingSpeaker::id }, Field{ "name", &MeetingSpeaker::name }, Field{ "from", &MeetingSpeaker::from } };

// A time without sound: the device changed, or the Mac slept. The file has silence there.
struct TrackGap {
    int64_t start_ms = 0, duration_ms = 0;
    bool    operator==(const TrackGap &) const = default;
};
template <> inline constexpr auto kFields<TrackGap> = std::tuple{ Field{ "start_ms", &TrackGap::start_ms }, Field{ "duration_ms", &TrackGap::duration_ms } };

struct TrackInfo {
    std::string           file;
    int                   sample_rate = 16'000;
    int64_t               samples     = 0;  // 0: the track has no sound.
    std::vector<TrackGap> gaps;
    std::string           warning;  // "digital_silence": the microphone gave only zeros for some seconds.
    bool                  operator==(const TrackInfo &) const = default;
};
template <> inline constexpr auto kFields<TrackInfo> = std::tuple{
    Field{ "file", &TrackInfo::file }, Field{ "sample_rate", &TrackInfo::sample_rate }, Field{ "samples", &TrackInfo::samples },
    Sparse{ "gaps", &TrackInfo::gaps }, Sparse{ "warning", &TrackInfo::warning },
};

// A title and a summary from a language model. Hex 3 made them; Cex only shows them.
struct MeetingNotes {
    std::string title, summary;
    bool        operator==(const MeetingNotes &) const = default;
};
template <> inline constexpr auto kFields<MeetingNotes> = std::tuple{ Field{ "title", &MeetingNotes::title }, Field{ "summary", &MeetingNotes::summary } };
struct MeetingChapter {
    std::string title, summary;
    int64_t     start_ms = 0;
    bool        operator==(const MeetingChapter &) const = default;
};
template <> inline constexpr auto kFields<MeetingChapter> = std::tuple{
    Field{ "title", &MeetingChapter::title }, Field{ "summary", &MeetingChapter::summary }, Field{ "start_ms", &MeetingChapter::start_ms },
};
struct MeetingCalendar {
    std::string              title;
    std::vector<std::string> attendees;
    bool                     operator==(const MeetingCalendar &) const = default;
};
template <> inline constexpr auto kFields<MeetingCalendar> = std::tuple{ Field{ "title", &MeetingCalendar::title }, Field{ "attendees", &MeetingCalendar::attendees } };

struct Meeting {
    int                            schema_version = 1;
    std::string                    id, title;  // The id is the start time. It is also the name of the folder.
    MeetingStatus                  status        = MeetingStatus::starting;
    int64_t                        created_at_ms = 0;
    std::optional<int64_t>         created_tz_offset_secs;  // Use `utc_offset()`.
    std::optional<int64_t>         ended_at_ms, duration_ms;
    TrackInfo                      system{ .file = "system.wav" }, microphone{ .file = "microphone.wav" };
    std::string                    warning;  // A problem that did not stop the recording.
    std::string                    error;    // Why the meeting failed.
    std::string                    app;      // The app of the call: "Zoom".
    std::string                    export_path, export_error;
    int64_t                        echoes = 0;  // The number of utterances that the microphone heard from the speakers of the Mac.
    std::string                    provisional_title;
    std::optional<MeetingNotes>    notes;
    std::string                    notes_error;
    std::optional<MeetingCalendar> calendar;
    TitleSource                    title_source = TitleSource::standard;
    std::vector<MeetingChapter>    chapters;
    bool                           retention_applies = true;  // False for meetings from Hex: Cex never deletes them.
    std::optional<int64_t>         audio_removed_at_ms;
    bool                           imported = false;  // From a file. All voices are in one track.
    std::vector<MeetingSpeaker>    speakers;

    // The library sets these members. They are not in the manifest.
    std::string    folder;
    bool           in_progress = false;  // A process records or transcribes this meeting now.
    TranscriptKind transcript  = TranscriptKind::missing;

    [[nodiscard]] std::string_view       shown_title() const;                     // The best title. Never empty.
    [[nodiscard]] std::string            label(const MeetingLine & line) const;   // "You", "Them", "Speaker", or a name.
    [[nodiscard]] int64_t                utc_offset() const;                      // Seconds. The date of a meeting stays the same on a journey.
    [[nodiscard]] int64_t                length_ms(int64_t now) const;            // Also during the recording.
    [[nodiscard]] const MeetingSpeaker * speaker(std::string_view speaker_id) const;
    std::string                          add_speaker(std::string name, NameSource from);  // Returns the new id.
    bool                                 name_speaker(std::string_view speaker_id, std::string name, NameSource from);  // False: a better source gave the name.
    TrackInfo &                          track(MeetingTrack t) { return t == MeetingTrack::system ? system : microphone; }
    bool                                 operator==(const Meeting &) const = default;
};
template <> inline constexpr auto kFields<Meeting> = std::tuple{
    Field{ "schema_version", &Meeting::schema_version },
    Field{ "id", &Meeting::id },
    Field{ "title", &Meeting::title },
    Field{ "status", &Meeting::status },
    Field{ "created_at_ms", &Meeting::created_at_ms },
    Sparse{ "created_tz_offset_secs", &Meeting::created_tz_offset_secs },
    Field{ "ended_at_ms", &Meeting::ended_at_ms },
    Field{ "duration_ms", &Meeting::duration_ms },
    Field{ "system", &Meeting::system },
    Field{ "microphone", &Meeting::microphone },
    Sparse{ "live_transcription_error", &Meeting::warning },
    Sparse{ "error", &Meeting::error },
    Sparse{ "app", &Meeting::app },
    Sparse{ "export_path", &Meeting::export_path },
    Sparse{ "export_error", &Meeting::export_error },
    Field{ "echo_suppressed_utterances", &Meeting::echoes },
    Sparse{ "provisional_title", &Meeting::provisional_title },
    Sparse{ "notes", &Meeting::notes },
    Sparse{ "notes_error", &Meeting::notes_error },
    Sparse{ "calendar", &Meeting::calendar },
    Field{ "title_source", &Meeting::title_source },
    Sparse{ "chapters", &Meeting::chapters },
    Sparse{ "retention_applies", &Meeting::retention_applies },
    Sparse{ "audio_removed_at_ms", &Meeting::audio_removed_at_ms },
    Sparse{ "imported", &Meeting::imported },
    Sparse{ "speakers", &Meeting::speakers },
};

Result<Meeting>          parse_manifest(std::string_view text);
std::vector<MeetingLine> parse_lines(std::string_view ndjson);  // Skips damaged rows.
std::string              line_row(const MeetingLine & line);    // One row of a transcript file.

// The name of a person for a transcript: one line without markup or invisible characters. Empty if the text is not a name,
// or if it is a label of the app such as "You".
std::string clean_speaker_name(std::string_view shown);
// The number of an id such as "s2" (`prefix` 's'), or 0 if the text is not an id.
uint32_t    id_number(std::string_view id, char prefix);
// The lowercase words of a text without punctuation, for the search and for the comparison of lines.
std::vector<std::string> spoken_words(std::string_view text);

inline constexpr int64_t kMaxTime = 253'402'300'799'000;  // The end of the year 9999. Larger times in a file are damaged.

}  // namespace cex
