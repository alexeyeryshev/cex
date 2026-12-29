#include "asr/speech.hpp"
#include "audio/devices.hpp"
#include "audio/pauses.hpp"
#include "base/paths.hpp"
#include "base/version.hpp"
#include "check.hpp"
#include "meetings/commands.hpp"
#include "meetings/control.hpp"
#include "meetings/mcp.hpp"
#include "meetings/meetings.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <fcntl.h>
#include <numbers>
#include <ranges>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>

namespace cex {

constexpr auto    kSystem = MeetingTrack::system, kMic = MeetingTrack::microphone;
constexpr int64_t kDay = 86'400'000, kLate = 1'797'839'940'000;  // 2026-12-20, 11:59 PM in California. In UTC, it is the next day.
constexpr int     kPst = -28'800, kPdt = -25'200;

// --- Helpers ------------------------------------------------------------------------------------------------

// A tone with syllables.
std::vector<float> voice(double seconds, double loud = 0.3, double tone = 390, double rhythm = 3) {
    std::vector<float> out(static_cast<size_t>(seconds * kSampleRate));
    for (const auto & [i, v] : std::views::zip(std::views::iota(0), out)) {
        const double t = 2 * std::numbers::pi * i / kSampleRate;
        v              = static_cast<float>(loud * (0.35 + 0.65 * std::max(0., std::sin(rhythm * t))) * std::sin(tone * t));
    }
    return out;
}
std::vector<float> silence(double seconds) { return std::vector<float>(static_cast<size_t>(seconds * kSampleRate)); }
void               mix(std::vector<float> & track, double at, std::span<const float> sound, float gain = 1) {
    for (const auto & [to, from] : std::views::zip(track | std::views::drop(static_cast<size_t>(at * kSampleRate)), sound)) to += from * gain;
}
std::vector<float> operator+(std::vector<float> a, const std::vector<float> & b) { return a.append_range(b), a; }

MeetingLine line(MeetingTrack t, int64_t start, int64_t end, std::string text, std::string speaker = {}) { return { t, start, end, std::move(text), std::move(speaker) }; }
std::string texts(std::span<const MeetingLine> lines) { return join(lines | std::views::transform(&MeetingLine::text), " | "); }
std::string text_of(const std::string & path) { return read_file(path).value_or("(no file)"); }
bool        near(int64_t a, int64_t b, int64_t by = 60) { return std::abs(a - b) <= by; }

// Writes a finished meeting into a library.
Meeting save(const MeetingLibrary & library, Meeting m, const std::vector<MeetingLine> & lines) {
    if (m.status == MeetingStatus::starting) m.status = MeetingStatus::complete;
    if (m.title.empty()) m.title = m.id;
    m.folder = library.root + '/' + m.id;
    CHECK(make_folders(m.folder) && library.publish(m, lines));
    return m;
}

// --- Names, times, and turns --------------------------------------------------------------------------------

TEST("names of speakers") {
    constexpr std::pair<std::string_view, std::string_view> kCases[] = {
        { "You", "" },          { "  them ", "" },  { "**Speaker**", "" },       { "Notes", "" },        { "   ---   ", "" },        { "", "" },
        { "Maya  Li ", "Maya Li" }, { "A\u200BB\u202E", "AB" }, { "Zoë\u00A0K", "Zoë K" }, { "\xFFJo", "Jo" },
        { "  **José**\n<script>[Admin]</script>  ", "José scriptAdmin/script" },
    };
    for (const auto & [shown, name] : kCases) CHECK_EQ(clean_speaker_name(shown), name);
    CHECK_EQ(clean_speaker_name(std::string(100, 'x')).size(), 64u);
    CHECK(id_number("s1", 's') == 1 && id_number("s42", 's') == 42);
    for (const auto id : { "", "s", "s0", "s01", "s-1", "speaker1", "p1" }) CHECK_EQ(id_number(id, 's'), 0u);

    Meeting m;  // A better source replaces a name.
    CHECK_EQ(m.add_speaker("A. Rivera", NameSource::call_app), "s1");
    CHECK(m.name_speaker("s1", "Alex Rivera", NameSource::calendar) && m.name_speaker("s1", "Alex (Lead)", NameSource::user));
    CHECK(!m.name_speaker("s1", "A. Rivera", NameSource::call_app));
    CHECK_EQ(m.label(line(kSystem, 0, 1, "", "s1")), "Alex (Lead)");
    CHECK(m.label(line(kSystem, 0, 1, "", "s2")) == "Them" && m.label(line(kMic, 0, 1, "")) == "You");
}

TEST("times and dates") {
    constexpr std::pair<std::string_view, int64_t> kOffsets[] = { { "90", 90'000 }, { "1:05", 65'000 }, { " 01:02:03 ", 3'723'000 }, { "0", 0 }, { "75:00", 4'500'000 },
                                                                  { "", -1 },       { "1:60", -1 },     { "1:2:3:4", -1 },           { "-5", -1 }, { "x", -1 }, { "1:", -1 } };
    for (const auto & [text, ms] : kOffsets) CHECK_EQ(parse_meeting_time(text).value_or(-1), ms);
    CHECK(meeting_time(0) == "00:00" && meeting_time(65'999) == "01:05" && meeting_time(3'723'000) == "1:02:03" && meeting_time(36'000'000) == "10:00:00");

    struct {
        int64_t          ms;
        int64_t          offset;
        std::string_view clock, date;
    } constexpr kClocks[] = {
        { kLate, kPst, "11:59 PM", "2026-12-20" },           { kLate + 120'000, kPst, "12:01 AM", "2026-12-21" }, { kLate, 0, "7:59 AM", "2026-12-21" },
        { 1'793'516'340'000, kPdt, "11:59 PM", "2026-10-31" }, { 1'793'525'400'000, kPst, "1:30 AM", "2026-11-01" }, { 0, 0, "12:00 AM", "1970-01-01" },
        { 0, kPst, "4:00 PM", "1969-12-31" },
    };
    for (const auto & c : kClocks) CHECK_EQ(clock_label(c.ms, c.offset), c.clock), CHECK_EQ(date_label(c.ms, c.offset), c.date);
    CHECK(standard_title("Zoom", kLate, kPst) == "Zoom call — 11:59 PM" && standard_title(" ", kLate, kPst) == "Meeting — 11:59 PM");

    const int64_t now = now_ms();
    const auto    day = [&](int64_t ms) { return day_label({ .created_at_ms = ms, .created_tz_offset_secs = local_utc_offset(ms) }, now); };
    CHECK(day(now) == "Today" && day(now - kDay) == "Yesterday" && day(kLate - 900 * kDay).size() == 10);
}

TEST("turns, Markdown, and subtitles") {
    const Meeting m{ .id = "1765731600000", .title = "DSP Sync", .created_at_ms = kLate, .created_tz_offset_secs = kPst, .duration_ms = 65'000, .app = "Slack huddles",
                     .notes = MeetingNotes{ "DSP Sync", "Locked the thresholds." }, .calendar = MeetingCalendar{ "Weekly", { "Ana ", "", "Ben" } }, .speakers = { { "s1", "Maya", NameSource::calendar } } };
    const MeetingLine lines[] = {
        // A line after a very short pause continues the sentence. An abbreviation keeps its capitals.
        line(kMic, 1000, 3000, "We wired the"), line(kMic, 3180, 5000, "Process tap into the."), line(kMic, 5200, 6800, "SPSC ring buffer."),
        line(kMic, 8000, 10'000, "Zero heap allocations in the callback."), line(kSystem, 45'000, 49'500, "Ship it to the isolated branch.", "s1"),
    };
    const auto turns = meeting_turns(m, lines);
    CHECK(turns.size() == 2 && turns[0].label == "You" && turns[1].label == "Maya" && turns[1].pause_ms == 35'000);
    CHECK_EQ(turns[0].text, "We wired the process tap into the SPSC ring buffer. Zero heap allocations in the callback.");
    CHECK(meeting_turns(m, lines, 12).size() == 3);

    CHECK_EQ(meeting_document(m, lines), "# DSP Sync\n\n- **Date:** 2026-12-20, 11:59 PM\n- **Duration:** 01:05\n- **App:** Slack huddles\n- **Calendar:** Weekly\n- **Attendees:** Ana, Ben\n"
                                         "\n## Summary\n\nLocked the thresholds.\n\n## Transcript\n\n"
                                         "**You** · 00:01\nWe wired the process tap into the SPSC ring buffer. Zero heap allocations in the callback.\n\n"
                                         "[pause 35s]\n\n**Maya** · 00:45\nShip it to the isolated branch.\n\n");
    CHECK(meeting_document(m, lines, false).contains("**Them** · 00:45\n") && meeting_document({}, {}).ends_with("## Transcript\n\n_No speech was transcribed._\n"));
    CHECK_EQ(meeting_srt(m, std::span(lines).last(2)), "1\n00:00:08,000 --> 00:00:10,000\nYou: Zero heap allocations in the callback.\n\n2\n00:00:45,000 --> 00:00:49,500\nMaya: Ship it to the isolated branch.\n");
    CHECK_EQ(meeting_vtt(m, std::span(lines).last(1)), "WEBVTT\n\n00:00:45.000 --> 00:00:49.500\n<v Maya>Ship it to the isolated branch.\n");
    CHECK_EQ(agent_prompt(m), "Read local meeting \"DSP Sync\" with `cex --meetings show 1765731600000` or search it with `cex --meetings search \"<topic>\" --meeting 1765731600000`.");
    CHECK_EQ(texts(lines_between(lines, 6'800, 45'000)), "Zero heap allocations in the callback.");

    struct {
        std::string_view first, second, text;
        int64_t          gap;
    } constexpr kJoints[] = {
        { "I said.", "Then go.", "I said. Then go.", 100 },      { "we use the", "Slack app", "we use the Slack app", 100 },  { "we use the", "Big app", "we use the big app", 499 },
        { "we use the", "Big app", "we use the Big app", 500 },  { "it is for", "I'm sure", "it is for I'm sure", 100 },      { "wait", ", what", "wait, what", 100 },
        { "open (", "Big", "open (big", 100 },                   { "Go to.", "New York", "Go to new York", 100 },             { "It is (ok)", "Big", "It is (ok) Big", 100 },
    };
    for (const auto & j : kJoints) {
        const MeetingLine two[] = { line(kMic, 0, 1000, std::string(j.first)), line(kMic, 1000 + j.gap, 3000, std::string(j.second)) };
        CHECK_EQ(meeting_turns({}, two)[0].text, j.text);
    }
}

TEST("manifest: the format of Hex, and damaged values") {
    Meeting m{ .id = "42", .title = "Call", .status = MeetingStatus::complete, .created_at_ms = 42, .created_tz_offset_secs = kPst };
    CHECK_EQ(to_json(m), R"({"schema_version":1,"id":"42","title":"Call","status":"complete","created_at_ms":42,"created_tz_offset_secs":-28800,"ended_at_ms":null,"duration_ms":null,)"
                         R"("system":{"file":"system.wav","sample_rate":16000,"samples":0},"microphone":{"file":"microphone.wav","sample_rate":16000,"samples":0},)"
                         R"("echo_suppressed_utterances":0,"title_source":"default","retention_applies":true})");
    m = { .id = "7", .title = "T", .status = MeetingStatus::failed, .created_at_ms = 7, .ended_at_ms = 9, .duration_ms = 2, .error = "e", .app = "Zoom", .echoes = 3, .notes = MeetingNotes{ "a", "b" },
          .title_source = TitleSource::user, .chapters = { { "c", "d", 5 } }, .retention_applies = false, .imported = true, .speakers = { { "s2", "Bo", NameSource::user } } };
    m.system = { "a.wav", 48'000, 9, { { 1, 2 } }, "digital_silence" };
    CHECK(parse_manifest(to_json(m)) == m);

    const auto parse = [](std::string_view more) {
        return parse_manifest(std::format(R"({{"id":"l","title":"Zoom call — 11:59 PM","status":"complete","created_at_ms":{},"app":"Zoom"{}}})", kLate, more));
    };
    // Hex 3 did not save the source of the title. A title that is not the standard one is from the user.
    CHECK(parse(R"(,"created_tz_offset_secs":-28800)")->title_source == TitleSource::standard && parse("")->title_source == TitleSource::user);
    CHECK(!parse(R"(,"created_tz_offset_secs":999999)")->created_tz_offset_secs && !parse("")->retention_applies && !parse(R"(,"duration_ms":-4)")->duration_ms);
    CHECK_EQ(parse(R"(,"system":{"file":"x.m4a","sample_rate":0,"samples":9})")->system.sample_rate, 16'000);
    CHECK_EQ(parse(R"(,"speakers":[{"id":"s1","name":"You"},{"id":"x","name":"Al"},{"id":"s2","name":"*Bo*"},{"id":"s2","name":"Cy"}])")->speakers.size(), 1u);
    CHECK(parse(R"(,"chapters":[{"title":"a","start_ms":-1},{"title":"b","start_ms":5}])")->chapters.size() == 1);
    for (const auto bad : { "", "[]", "{}", R"({"id":"a","title":"b","status":"odd","created_at_ms":1})", R"({"id":"a","title":"b","status":"complete"})",
                            R"({"id":1,"title":"b","status":"complete","created_at_ms":1})" })
        CHECK(!parse_manifest(bad));

    const auto lines = parse_lines("{\"source\":\"mic\",\"start_ms\":1,\"end_ms\":2,\"text\":\"a\"}\nnot json\n\n{\"source\":\"system\",\"start_ms\":-1,\"end_ms\":2,\"text\":\"b\"}\n"
                                   "{\"source\":\"tv\",\"start_ms\":1,\"end_ms\":2,\"text\":\"c\"}\n{\"source\":\"system\",\"start_ms\":3,\"end_ms\":4,\"text\":\"d\",\"speaker\":\"s01\"}");
    CHECK(lines.size() == 2 && lines[0] == line(kMic, 1, 2, "a") && lines[1] == line(kSystem, 3, 4, "d"));
    CHECK_EQ(line_row(line(kSystem, 1, 2, "a\"b", "s1")), "{\"source\":\"system\",\"start_ms\":1,\"end_ms\":2,\"text\":\"a\\\"b\",\"speaker\":\"s1\"}\n");
}

// --- The library --------------------------------------------------------------------------------------------

TEST("library: the status after a crash") {
    const TempFolder     dir;
    const MeetingLibrary library{ .root = dir.path };
    using enum MeetingStatus;
    struct {
        MeetingStatus saved;
        bool          writer, finished;
        MeetingStatus shown;
    } constexpr kCases[] = {
        { recording, true, false, recording },     { recording, false, false, interrupted }, { transcribing, true, false, transcribing }, { transcribing, false, true, complete },
        { interrupted, false, true, complete },    { failed, false, true, complete },        { failed, false, false, failed },            { complete, false, false, interrupted },
        { complete, false, true, complete },
    };
    for (const auto & [i, c] : std::views::zip(std::views::iota(1), kCases)) {
        const auto name = std::format("m{}", i);
        Meeting    m{ .id = name, .title = "Call", .status = c.saved, .created_at_ms = i };
        m.folder = dir / name;
        CHECK(make_folders(m.folder) && save_manifest(m) && write_wav(m.folder + "/microphone.wav", silence(2)));
        if (c.finished) CHECK(write_file(m.folder + "/transcript.ndjson", ""));
        const Fd lock(c.writer ? ::open((m.folder + "/.writer").c_str(), O_RDWR | O_CREAT | O_EXLOCK, 0600) : -1);
        const auto now = library.load(m.folder);
        CHECK(now && now->status == c.shown && now->in_progress == c.writer);
        if (c.saved == recording) CHECK_EQ(now->duration_ms.value_or(0), 2000);  // The file tells it.
    }
    Meeting damaged{ .id = "m0", .title = "Call", .status = recording, .created_at_ms = 1, .system = { .file = "system.wav", .samples = INT64_MAX / 2 } };
    damaged.folder = dir / "m0";
    CHECK(make_folders(damaged.folder) && save_manifest(damaged) && !library.load(damaged.folder)->duration_ms);
}

TEST("library: find, rename, speakers, delete, and the exported file") {
    const TempFolder     dir;
    const MeetingLibrary library{ .root = dir / "meetings", .exports = dir / "exports" };
    CHECK_EQ(library.find("latest").error().message, "no recorded meetings found");
    const std::string title = "Zoom call — 11:59 PM", date = "- **Date:** 2026-12-20, 11:59 PM\n";
    save(library, { .id = "m-old", .created_at_ms = 5 }, {});
    save(library, { .id = "m-late", .title = title, .created_at_ms = kLate, .created_tz_offset_secs = kPst, .ended_at_ms = kLate + 120'000, .app = "Zoom", .title_source = TitleSource::call },
         { line(kMic, 0, 1500, "opening line"), line(kSystem, 2000, 3500, "closing line"), line(kSystem, 9000, 9500, "last line") });
    CHECK(write_file(dir / "meetings/.hidden", "") && make_folders(dir / "meetings/no-manifest"));

    CHECK(library.list().size() == 2 && library.find("")->id == "m-late" && library.find(" latest ")->id == "m-late" && library.find("m-o")->id == "m-old");
    CHECK(library.find("m-").error().message == "ambiguous meeting prefix 'm-'" && library.find("x").error().message == "meeting 'x' not found");

    // The file, the copy command, and the MCP server give the same text, also in another time zone.
    const auto same = [&](std::string_view path) {
        const auto m = *library.find("m-late");
        CHECK_EQ(m.export_path, dir.path + "/exports/" + std::string(path));
        const auto text = text_of(m.export_path);
        CHECK(text.contains(date) && text == meeting_document(m, library.lines(m)));
        const auto reply = json::parse(McpServer(library).answer(R"({"jsonrpc":"2.0","id":1,"method":"resources/read","params":{"uri":"hex-meeting://m-late"}})", kLate + 200'000));
        CHECK(reply && (*reply->find("result")->find("contents")->array())[0].str("text") == text);
        return text;
    };
    const std::string first = "2026-12-20 - Zoom call — 11-59 PM (m-late).md";
    CHECK(same(first).starts_with("# " + title + "\n\n"));
    CHECK(library.name_speaker("m-late", "new", "Alex") == "s1" && library.name_speaker("m-late", "s1", " Alexa ") == "s1" && same(first).contains("**Them** · 00:02"));
    CHECK(library.find("m-late")->speakers == std::vector{ MeetingSpeaker{ "s1", "Alexa", NameSource::user } });
    CHECK(!library.name_speaker("m-late", "s1", "them") && !library.name_speaker("m-late", "x1", "Al"));

    const auto turns = meeting_turns(*library.find("m-late"), library.lines(*library.find("m-late")));
    CHECK(turns.size() == 3 && library.delete_turn("m-late", turns[1]) == size_t{ 1 } && !same(first).contains("closing line"));
    CHECK(library.rename("m-late", " Late: Sync? ")->title_source == TitleSource::user);
    CHECK(same("2026-12-20 - Late- Sync- (m-late).md").starts_with("# Late: Sync?\n\n") && !file_exists(dir / "exports/" + first) && !library.rename("m-late", "  "));
    CHECK(text_of(dir / "meetings/m-late/transcript.md") == "# Late: Sync?\n\n**00:00 You**  opening line\n**00:09 Them**  last line\n");

    std::vector<std::string> trashed;
    const Trash              trash = [&](const std::string & path) -> Result<> { return trashed.push_back(path), Result<>{}; };
    CHECK(library.remove(*library.find("m-late"), trash) && trashed == std::vector{ dir / "meetings/m-late", dir / "exports/2026-12-20 - Late- Sync- (m-late).md" });

    CHECK_EQ(save({ library.root, library.exports, false }, { .id = "m-plain", .created_at_ms = kLate, .created_tz_offset_secs = 0 }, {}).export_path, dir / "exports/2026-12-21-m-plain.md");
    CHECK(save({ library.root, "/dev/null/x" }, { .id = "m-e", .created_at_ms = 1 }, {}).export_error == "could not create export folder /dev/null/x");
}

TEST("library: old meetings") {
    using enum MeetingStatus;
    const int64_t end   = 1'765'732'014'000;
    const Meeting all[] = { { .id = "a", .status = complete, .created_at_ms = end - 9 * kDay, .ended_at_ms = end }, { .id = "b", .status = complete, .created_at_ms = end, .retention_applies = false },
                            { .id = "c", .status = interrupted, .created_at_ms = end }, { .id = "d", .status = complete, .created_at_ms = end - kDay } };
    const auto    ids   = [&](Retention keep, int64_t now) { return join(expired_meetings(all, keep, now) | std::views::transform(&Meeting::id), ""); };
    CHECK(ids(Retention::week, end + 2 * kDay) == "" && ids(Retention::day, end + 2 * kDay) == "ad" && ids(Retention::off, end + 6 * kDay) == "d" && ids(Retention::forever, end + 999 * kDay) == "");
}

TEST("library: the meetings that wait for their transcript") {
    using enum MeetingStatus;
    const Meeting open{ .id = "a", .status = interrupted, .created_at_ms = kLate };
    const auto    waits = [&](auto change, Retention keep = Retention::week, int64_t days = 1) {
        Meeting m = open;
        change(m);
        return unfinished_meetings({ &m, 1 }, keep, kLate + days * kDay).size() == 1;
    };
    const auto same = [](Meeting &) {};
    CHECK(waits(same) && !waits(same, Retention::week, 8) && !waits(same, Retention::off, 8) && waits(same, Retention::forever, 999));
    CHECK(!waits([](Meeting & m) { m.status = complete; }) && !waits([](Meeting & m) { m.status = failed; }) && !waits([](Meeting & m) { m.error = "no"; }));
    CHECK(!waits([](Meeting & m) { m.in_progress = true; }) && !waits([](Meeting & m) { m.imported = true; }) && !waits([](Meeting & m) { m.audio_removed_at_ms = 1; }));
    CHECK(!waits([](Meeting & m) { m.retention_applies = false; }));  // A copy from Hex stays as it is.
}

TEST("library: the meetings of Hex") {
    const TempFolder     dir;
    const MeetingLibrary hex{ .root = dir / "hex", .exports = dir / "hex-exports" }, library{ .root = dir / "cex" };
    const auto           add = [&](const std::string & id, const std::string & system, const std::string & microphone, std::initializer_list<std::string_view> files) {
        save(hex, { .id = id, .created_at_ms = 1'765'000'000'000, .created_tz_offset_secs = kPst, .system = { .file = system, .sample_rate = 48'000, .samples = 100 }, .microphone = { .file = microphone },
                    .app = "Zoom", .speakers = { { "s1", "Alex" } } }, { line(kSystem, 0, 9, id) });
        for (const auto f : files) CHECK(write_file(std::format("{}/{}/{}", hex.root, id, f), f));
    };
    const auto link = [&](const std::string & to, const std::string & from) { CHECK(::symlink(to.c_str(), (hex.root + from).c_str()) == 0); };
    add("m-m4a", "system.m4a", "microphone.m4a", { "system.m4a", "microphone.m4a", "transcript.rolling.ndjson" });
    add("m-custom", "remote.m4a", "absent.m4a", { "remote.m4a" });
    add("m-trav", "../escape.m4a", "MANIFEST.json", {});
    add("m-link", "system.m4a", "", {});
    add("m-dangle", "system.m4a", "", {});
    add("m-here", "system.wav", "", { "system.wav" });
    CHECK(write_file(dir / "hex/escape.m4a", "secret") && write_file(dir / "outside", "secret"));
    link(dir / "outside", "/m-link/system.m4a");
    link(dir / "nothing", "/m-dangle/system.m4a");
    link(dir / "hex/m-m4a", "/m-folder-link");
    CHECK(make_folders(dir / "hex/m-empty") && make_folders(dir / "hex/m-bad") && write_file(dir / "hex/m-bad/manifest.json", "{not json"));
    save(library, { .id = "m-here", .title = "Mine", .created_at_ms = 1 }, {});

    const auto original = text_of(dir / "hex/m-m4a/manifest.json");
    const auto copied   = library.import_hex(hex.root);
    CHECK(copied && copied->imported == 3 && copied->skipped == 6);
    CHECK_EQ(join(copied->warnings, "\n"), "m-custom: missing manifest audio file 'absent.m4a'\nm-dangle: refusing symlinked file 'system.m4a'\nm-link: refusing symlinked file 'system.m4a'\n"
                                           "m-trav: skipping unsafe manifest audio filename '../escape.m4a'\nm-trav: skipping unsafe manifest audio filename 'MANIFEST.json'");
    CHECK_EQ(join(list_folder(library.root) | std::views::transform(&FileInfo::name), " "), "m-custom m-here m-m4a m-trav");
    CHECK_EQ(join(list_folder(dir / "cex/m-m4a") | std::views::transform(&FileInfo::name), " "), "manifest.json microphone.m4a system.m4a transcript.md transcript.ndjson transcript.rolling.ndjson");

    auto want = *hex.find("m-m4a"), got = *library.find("m-m4a");
    want.retention_applies = false;
    want.export_path.clear();
    want.folder = got.folder;
    CHECK(got == want && texts(library.lines(got)) == "m-m4a" && text_of(dir / "cex/m-m4a/system.m4a") == "system.m4a" && text_of(dir / "cex/m-custom/remote.m4a") == "remote.m4a");
    CHECK(text_of(dir / "hex/m-m4a/manifest.json") == original && file_exists(hex.find("m-m4a")->export_path) && library.find("m-here")->title == "Mine");
    CHECK(library.import_hex(hex.root)->imported == 0 && library.import_hex(library.root)->skipped == 0 && !library.import_hex(dir / "nothing"));
}

TEST("search: stems, one wrong letter, and the order") {
    MeetingIndex index;
    index.add({ .id = "1", .title = "Planning", .app = "Zoom", .notes = MeetingNotes{ "", "The release checklist." } },
              std::vector{ line(kSystem, 1000, 2000, "Parakeet transcribed the remote track cleanly."), line(kMic, 65'000, 66'000, "We ship on Friday.") });
    index.add({ .id = "2", .title = "Lunch", .title_source = TitleSource::user },
              std::vector{ line(kSystem, 0, 900, "The track of the train, and another track."), line(kMic, 9000, 9900, "Ünal said: 日本語 works.") });
    const auto find = [&](std::string_view query, bool fuzzy = false) {
        return join(index.search(query, fuzzy) | std::views::transform([](const MeetingHit & h) { return std::format("{}@{}:{}", h.meeting_id, h.start_ms, h.speaker); }), " ");
    };
    constexpr std::pair<std::string_view, std::string_view> kCases[] = {
        { "transcribing", "1@1000:Them" }, { "paraket", "" },            { "check", "1@0:Summary" },      { "zoom", "1@0:Summary" }, { "Track", "2@0:Them 1@1000:Them" }, { "plan", "1@0:Summary" },
        { "friday ship", "1@65000:You" },  { "ünal", "2@9000:You" },     { "日本語", "2@9000:You" },        { "", "" },                { "?!", "" },                        { "xyz", "" },
        { "pl", "" },
    };
    for (const auto & [query, hits] : kCases) CHECK_EQ(find(query), hits);
    CHECK(find("paraket", true) == "1@1000:Them" && index.search("track", true, 1).size() == 1);
    CHECK(index.search("friday")[0].title == "Planning" && index.search("friday")[0].snippet == "We ship on Friday." && index.search("friday")[0].score > 0);

    // Hits with the same score: the newest meeting first, and in a meeting the first passage first.
    MeetingIndex same;
    for (const char * id : { "1", "3", "2" }) same.add({ .id = id }, std::vector{ line(kSystem, 0, 900, "Ship it."), line(kMic, 5000, 5900, "Ship it.") });
    const auto order = [&](size_t limit) { return join(same.search("ship", false, limit) | std::views::transform([](const MeetingHit & h) { return std::format("{}@{}", h.meeting_id, h.start_ms); }), " "); };
    CHECK_EQ(order(25), "3@0 3@5000 2@0 2@5000 1@0 1@5000");
    CHECK(order(3) == "3@0 3@5000 2@0" && order(0).empty());
}

// --- The sound ----------------------------------------------------------------------------------------------

TEST("echo: the speakers of the Mac in the microphone") {
    std::vector<float> system = silence(16), mic = silence(16);
    // The microphone hears the others 120 ms later and 14 dB weaker. The user interrupts them once.
    for (const auto & [at, sound] : { std::pair(1.0, voice(5.5, .44, 380, 3.2)), std::pair(7.5, voice(2, .40, 360, 2.5)), std::pair(10.5, voice(4.5, .44, 410, 2.9)) })
        mix(system, at, sound), mix(mic, at + .12, sound, .2f);
    mix(mic, 7.62, voice(2, .62, 520, 5.7));
    MeetingLevels levels;
    levels.add(kSystem, system);
    levels.add(kMic, mic);
    std::vector lines{
        line(kSystem, 1000, 6500, "Let us review the quarterly latency numbers now."), line(kMic, 1120, 6620, "let us review the quarterly latency numbers"),
        line(kSystem, 7500, 9500, "Should we ship the fallback flag enabled?"),        line(kMic, 7600, 9500, "No, keep the default conservative until benchmarks finish."),
        line(kMic, 9700, 10'200, "Sounds right."),
    };
    auto unlike = lines;
    unlike[1].text = "lettuce revue the court early late and see";  // The loudness alone is enough.
    for (auto * all : { &lines, &unlike }) CHECK(remove_echoes(*all, levels) == 1 && all->size() == 4 && (*all)[2].text.starts_with("No, keep") && all->back().text == "Sounds right.");

    MeetingLevels wireless;  // A Bluetooth speaker answers after 260 ms.
    system = silence(6), mic = silence(6);
    mix(system, 1, voice(3, .42, 430, 2.7));
    mix(mic, 1.26, voice(3, .42, 430, 2.7), .24f);
    wireless.add(kSystem, system);
    wireless.add(kMic, mic);
    std::vector bluetooth{ line(kSystem, 1000, 4000, "One two three."), line(kMic, 1260, 4260, "Something else.") };
    CHECK(remove_echoes(bluetooth, wireless) == 1 && bluetooth.size() == 1);

    // Without the loudness, the same words tell it. With headphones, the microphone is silent while the others speak.
    std::vector words{ line(kSystem, 0, 2000, "We ship it on Friday"), line(kMic, 100, 2100, "we ship it Friday"), line(kMic, 5000, 6000, "We ship it on Friday") };
    CHECK(remove_echoes(words, {}) == 1 && words.size() == 2);
    MeetingLevels headphones;
    headphones.add(kSystem, voice(3) + silence(3));
    headphones.add(kMic, silence(3) + voice(3));
    std::vector answer{ line(kSystem, 0, 3000, "Do we ship it?"), line(kMic, 3000, 6000, "We ship it") };
    CHECK(remove_echoes(answer, headphones) == 0);
}

TEST("levels: silence without memory for each sample") {
    MeetingLevels a, b;
    const auto    sound = voice(1);
    a.add(kMic, std::span(sound).first(1000));
    a.skip(kMic, 10'000);
    a.add(kMic, sound);
    b.add(kMic, std::vector(sound.begin(), sound.begin() + 1000) + std::vector<float>(10'000) + sound);
    CHECK(std::ranges::equal(a.of(kMic), b.of(kMic)) && a.of(kMic).size() == 27'000 / 320 && a.of(kSystem).empty());
}

TEST("chunker: pauses, breaths, and a voice without a pause") {
    struct Want {
        double begin, end;  // In seconds.
        bool   overlaps = false;
    };
    const auto talk = [](std::initializer_list<std::pair<double, double>> quiet) {  // 20 seconds of a voice, quiet from here to there.
        auto pcm = voice(20, .3, 390, 4);
        for (const auto & [from, to] : quiet) std::ranges::fill(std::span(pcm).subspan(static_cast<size_t>(from * kSampleRate), static_cast<size_t>((to - from) * kSampleRate)), 0.f);
        return pcm;
    };
    const struct {
        std::vector<float> pcm;
        std::vector<Want>  parts;
    } cases[] = {
        { silence(30), {} },
        { silence(1) + voice(2), { { 0, 3 } } },
        { silence(1) + voice(6) + silence(1) + voice(2), { { 0, 7.3 }, { 7.3, 10 } } },                          // The pause.
        { silence(1) + voice(3) + silence(1) + voice(3) + silence(1) + voice(1), { { 0, 8.3 }, { 8.3, 10 } } },  // Not before 6 seconds.
        { talk({ { 10, 10.2 } }), { { 0, 10.08 }, { 10.08, 20 } } },                                             // A breath.
        { talk({ { 7, 7.2 }, { 13.8, 14.8 } }), { { 0, 7.08 }, { 7.08, 14.1 }, { 14.1, 20 } } },                 // A pause starts, and then the first part gets too long.
        { voice(30, .3, 390, 4), { { 0, 14 }, { 12, 26, true }, { 24, 30, true } } },
        { silence(20) + voice(1), { { 12, 21 } } },  // The part before it had no words.
    };
    for (const auto & c : cases) {
        MeetingChunker                    chunker(1600);
        std::vector<MeetingChunker::Part> parts;
        for (std::span<const float> rest = c.pcm; !rest.empty();) {
            const size_t n = std::min<size_t>(rest.size(), rng()() % 3000 + 1);
            parts.append_range(chunker.add(rest.first(n)));
            rest = rest.subspan(n);
        }
        parts.append_range(chunker.finish());
        if (!CHECK_EQ(parts.size(), c.parts.size())) continue;
        for (const auto & [part, want] : std::views::zip(parts, c.parts)) {
            const auto at = [](double s) { return 1600 + static_cast<int64_t>(s * kSampleRate); };
            CHECK(part.begin == at(want.begin) && part.end == at(want.end));
            CHECK(part.overlaps == want.overlaps && part.speech_begin >= part.begin && part.speech_end <= part.end && part.end - part.begin <= 14 * kSampleRate);
        }
    }
}

TEST("voices: who speaks in the call") {
    MeetingVoices  voices;
    const auto     look = [&](int64_t at, std::string who, bool certain = true, int took = 5) {
        voices.add({ .people = { { "U1", "Me", true }, { "U2", "Alice" }, { "U3", "Bob" } }, .speaker = std::move(who), .certain = certain, .took = std::chrono::milliseconds(took) }, at);
    };
    for (const int at : { 0, 500 }) look(at, "U2");
    look(1000, "");  // A breath.
    for (const int at : { 1500, 2000 }) look(at, "U2");
    for (const int at : { 2500, 3000, 3500, 4000 }) look(at, "U3");
    look(4500, "", false);
    look(5000, "U3");
    voices.add({ .people = { { "U2", "Alice" } }, .speaker = "U9" }, 5100);  // Damaged.
    std::vector lines{ line(kSystem, 200, 1800, "from Alice"),    line(kMic, 300, 1200, "from me"),       line(kSystem, 1800, 2800, "from both"),
                       line(kSystem, 2600, 3900, "from Bob"),     line(kSystem, 4100, 4900, "not certain"), line(kSystem, 6000, 7000, "no looks") };
    const auto names = [&](const Meeting & m) { return join(lines | std::views::transform([&](const MeetingLine & l) { return m.speaker(l.speaker) ? m.speaker(l.speaker)->name : "-"; }), " "); };
    Meeting    m;
    CHECK(voices.name(m, lines) && !voices.name(m, lines));
    CHECK_EQ(names(m), "Alice - - Bob - -");
    CHECK(m.name_speaker(lines[0].speaker, "Alicia", NameSource::user));
    voices.add({ .people = { { "U2", "Alice (Slack)" } } }, 9000);
    voices.name(m, lines);
    CHECK_EQ(names(m), "Alicia - - Bob - -");

    MeetingVoices two;  // The only other person says everything on the system track.
    two.add({ .people = { { "U1", "Me", true }, { "U2", "Dana" } } }, 0);
    Meeting call;
    lines = { line(kSystem, 500, 2000, "Just us two"), line(kMic, 2100, 3000, "Yep") };
    CHECK(two.name(call, lines) && names(call) == "Dana -");

    MeetingVoices slow;  // The app answered too late, so nobody knows the moment.
    for (int at = 0; at <= 2000; at += 500) slow.add({ .people = { { "U2", "Alice" }, { "U3", "Bob" } }, .speaker = "U2", .took = 700ms }, at);
    lines = { line(kSystem, 200, 1800, "x") };
    Meeting late;
    CHECK(!slow.name(late, lines) && names(late) == "-");
}

TEST("the sound file of a track") {
    const TempFolder dir;
    const auto       sound = voice(3);
    const auto       same = [](std::span<const float> a, std::span<const float> b, float by) {
        return a.size() == b.size() && std::ranges::all_of(std::views::zip(a, b), [&](const auto & p) { return std::abs(std::get<0>(p) - std::get<1>(p)) <= by; });
    };
    auto track = TrackWriter::create(dir / "track.wav");
    CHECK(track && track->add(std::span(sound).first(1000)) && track->skip(500) && track->add(std::span(sound).subspan(1000)) && track->samples() == 48'500);
    CHECK(track->add(std::vector<float>{ 2, -2, NAN }) && track->read(48'500, 48'502) == std::vector{ 32'767.f / 32'768, -32'767.f / 32'768 });
    const auto all = read_audio(dir / "track.wav").value_or(std::vector<float>{});
    CHECK(all.size() == 48'503 && same(std::span(all).first(1000), std::span(sound).first(1000), 1e-4f) && same(std::span(all).subspan(1500, 47'000), std::span(sound).subspan(1000), 1e-4f));
    CHECK(std::ranges::all_of(std::span(all).subspan(1000, 500), [](float v) { return v == 0; }) && !track->read(48'000, 49'000));
    CHECK(!TrackWriter::create("/dev/null/x.wav"));

    // A crash can leave half a sample at the end, and a header that does not know the last sound.
    std::string bytes = text_of(dir / "track.wav") + 'x';
    std::ranges::fill(std::span(bytes).subspan(40, 4), '\0');
    CHECK(write_file(dir / "cut.wav", bytes));
    auto cut = TrackWriter::open(dir / "cut.wav");
    CHECK(cut && cut->samples() == 48'503 && read_audio(dir / "cut.wav") == all && cut->add(sound) && cut->samples() == 96'503);
    CHECK(write_file(dir / "short.wav", "RIFF") && TrackWriter::open(dir / "short.wav")->samples() == 0 && !TrackWriter::open(dir / "missing.wav"));
}

// --- One recording ------------------------------------------------------------------------------------------

// A folder with one recording.
struct Take {
    const TempFolder     dir;
    const MeetingLibrary library{ .root = dir / "meetings", .exports = dir / "exports" };
    Settings             settings;
    MeetingRecording     recording = *MeetingRecording::create(library.root, new_meeting({ .title = "Sync", .app = "Zoom" }));

    // Gives the parts that wait to `model`. Returns their number.
    size_t recognize(const Fn<Result<std::string>(const MeetingRecording::Part &)> & model) {
        size_t n = 0;
        for (; const auto part = recording.next(); ++n) recording.done(model(*part), settings);
        return n;
    }
    std::string        file(std::string_view name) const { return recording.meeting().folder + '/' + std::string(name); }
    const Meeting &    finish() { return recording.publish(library, true); }
};
constexpr auto kSay = [](std::string text) { return [=](const MeetingRecording::Part &) -> Result<std::string> { return text; }; };

TEST("recording: two tracks with an echo") {
    Take t;
    t.settings.replacements = { { "blood hex", "Blood Hex" }, { "para keet", "Parakeet" } };
    auto system = silence(14), mic = silence(14);
    mix(system, .5, voice(6, .42));
    mix(mic, .6, voice(6, .42), .18f);
    mix(mic, 8.8, voice(4, .52, 510, 4.8));
    t.recording.add(kSystem, system);
    t.recording.add(kMic, mic);
    t.recording.end(now_ms());
    t.recognize([](const auto & part) -> Result<std::string> { return part.start_ms < 6000 ? "para keet transcribed the remote track cleanly" : "blood hex kept dictation latency under one second"; });
    CHECK(file_exists(t.file("transcript.rolling.ndjson")) && t.recording.lines().size() == 3);

    const Meeting m = t.finish();
    CHECK(m.status == MeetingStatus::complete && m.echoes == 1 && m.title == "Sync" && m.system.samples == 224'000 && m.warning.empty() && !m.in_progress);
    const auto lines = t.library.lines(m);
    CHECK(lines == t.recording.lines() && lines.size() == 2 && lines[0].text.starts_with("Parakeet") && lines[1].text.starts_with("Blood Hex"));
    CHECK(near(lines[0].start_ms, 500) && near(lines[0].end_ms, 6500) && near(lines[1].start_ms, 8800) && near(lines[1].end_ms, 12'800));
    CHECK(file_exists(m.export_path) && !file_exists(t.file("transcript.rolling.ndjson")));
    auto saved = *t.library.find(m.id);
    CHECK(saved == m && saved.transcript == TranscriptKind::finished);
}

TEST("recording: a crash at any time") {
    Take       t;
    const auto first = voice(.1, .2, 430, 2), next = voice(1, .2, 620, 2);
    t.recording.add(kMic, first);
    t.recording.add(kMic, next);
    const auto saved = read_audio(t.file("microphone.wav"));
    CHECK(saved && saved->size() == 17'600 && std::abs((*saved)[741] - first[741]) < 1e-4f && std::abs((*saved)[8296] - next[6696]) < 1e-4f);
    CHECK(t.library.find("latest")->in_progress && t.library.find("latest")->duration_ms == 1100);

    // Two seconds are lost, and a last short sound follows.
    t.recording.skip(kMic, 2 * kSampleRate, true);
    t.recording.add(kMic, first);
    t.recognize(kSay("Hello."));
    t.recording.interrupt(now_ms());
    const auto all = read_audio(t.file("microphone.wav"));
    CHECK(all && all->size() == 51'200 && (*all)[17'600] == 0 && (*all)[49'599] == 0 && std::abs((*all)[50'341] - first[741]) < 1e-4f);
    t.recording = *MeetingRecording::create(t.dir / "other", new_meeting({}));  // Releases the lock.
    const auto m = *t.library.find("latest");
    CHECK(m.status == MeetingStatus::interrupted && !m.in_progress && m.microphone.samples == 51'200 && m.microphone.gaps == std::vector{ TrackGap{ 1100, 2000 } });
    CHECK(m.transcript == TranscriptKind::rolling && texts(t.library.lines(m)) == "Hello.");
}

TEST("recording: many parts wait, and parts fail") {
    Take t;
    for (int i = 0; i < 25; ++i) t.recording.add(i % 2 ? kMic : kSystem, voice(.6)), t.recording.skip(i % 2 ? kMic : kSystem, kSampleRate, false);
    t.recording.end(now_ms());
    int runs = 0;
    CHECK_EQ(t.recognize([&](const auto & part) -> Result<std::string> {
        ++runs;
        if (part.track == kMic && part.start_ms < 100) return fail("Metal is busy");  // This part fails two times,
        if (runs == 10) return fail("once");                                          // and another one only one time.
        return std::format("{} {}.", name_of(part.track), part.start_ms / 1000);
    }), 27u);
    CHECK(t.recording.lines().size() == 24 && std::ranges::is_sorted(t.recording.lines(), {}, by_time));
    const auto & m = t.finish();
    CHECK(m.status == MeetingStatus::complete);
    CHECK_EQ(m.warning, "1 meeting segment could not be transcribed (Metal is busy). Audio is saved in the meeting folder.");
    CHECK(text_of(t.file("transcript.error")) == m.warning && t.library.find("latest")->warning == m.warning);
}

TEST("recording: an answer never comes before its question") {
    Take t;
    t.recording.add(kMic, silence(4) + voice(.5, .21, 510, 2));
    t.recording.skip(kMic, 1, false);
    t.recording.add(kSystem, voice(1) + silence(5));
    t.recording.end(now_ms());
    t.recognize([](const auto & part) -> Result<std::string> { return part.track == kMic ? "An answer." : "A question?"; });
    const auto & lines = t.recording.lines();
    CHECK(lines.size() == 2 && lines[0].text == "A question?" && near(lines[0].start_ms, 0) && near(lines[0].end_ms, 1000) && near(lines[1].start_ms, 4000) && near(lines[1].end_ms, 4500));
    CHECK(parse_lines(text_of(t.file("transcript.rolling.ndjson")))[0].text == "An answer.");  // The order of the recognition.
}

TEST("recording: a voice without a pause gives no words two times") {
    Take t;
    t.recording.add(kSystem, voice(20, .3, 390, 4));
    t.recording.end(now_ms());
    size_t n = 0;
    t.recognize([&](const auto &) -> Result<std::string> { return n++ ? "CoreAudio, process tap into a lock free ring" : "we routed system audio through coreaudio process tap"; });
    CHECK(t.recording.lines().size() == 2 && t.recording.lines()[1].text.contains("nto a lock free ring") && !t.recording.lines()[1].text.contains("tap"));
}

TEST("recording: without a model, without sound, and with one track") {
    using enum MeetingStatus;
    const struct {
        std::vector<float> system, mic;
        MeetingStatus      status;
        std::string_view   error, warning;
    } cases[] = {
        { {}, {}, failed, "No meeting audio was captured", "" },
        { voice(1), voice(1), failed, "2 meeting segments could not be transcribed (no model). Audio is saved in the meeting folder.", "" },
        { silence(2), {}, complete, "", "Microphone audio was unavailable" },
        { {}, silence(2), complete, "", "System audio was unavailable" },
    };
    for (const auto & c : cases) {
        Take t;
        t.recording.add(kSystem, c.system);
        t.recording.add(kMic, c.mic);
        t.recording.end(now_ms());
        t.recording.drop_parts("no model");
        CHECK(!t.recording.next());
        const auto & m = t.finish();
        CHECK(m.status == c.status && t.library.find("latest")->status == c.status);
        CHECK_EQ(m.error, c.error);
        if (c.error.empty()) CHECK_EQ(m.warning, c.warning);
    }
    Take t;  // The microphone of a closed Mac gives only zeros.
    t.recording.add(kSystem, voice(6));
    t.recording.add(kMic, silence(6));
    CHECK(::unlink(t.file("system.wav").c_str()) == 0);  // Another program deletes the file. The recording continues.
    t.recording.add(kSystem, voice(1));
    t.recording.end(now_ms());
    CHECK(t.recording.meeting().microphone.warning == "digital_silence" && t.recording.meeting().system.samples == 112'000);
}

TEST("recording: one track fails") {
    const TempFolder dir;
    Meeting          meeting = new_meeting({});
    meeting.microphone.file  = "no/microphone.wav";
    auto recording           = *MeetingRecording::create(dir.path, meeting);
    recording.add(kMic, voice(1));
    recording.add(kSystem, voice(1));
    recording.end(now_ms());
    CHECK(recording.meeting().system.samples == kSampleRate && recording.meeting().warning == "Microphone audio was unavailable" && recording.next()->track == kSystem);
    CHECK(MeetingRecording::create(dir.path, meeting).error().message == "Meeting already exists" && !MeetingRecording::create("/dev/null", meeting));
}

TEST("recording: from files") {
    Take       t;
    const auto a = voice(2) + silence(1) + voice(2, .28, 510), b = voice(1);
    CHECK(write_wav(t.dir / "a.wav", a) && write_wav(t.dir / "b.wav", b));
    t.recording.read(kSystem, *AudioReader::open(t.dir / "a.wav"));
    t.recording.read(kMic, *AudioReader::open(t.dir / "b.wav"));
    CHECK(t.recognize(kSay("words")) == 2 && t.recording.ended());
    const auto & m = t.finish();
    CHECK(m.status == MeetingStatus::complete && m.duration_ms == 5000 && m.system.samples == std::ssize(a) && m.microphone.samples == std::ssize(b));
}

// --- The class of the app -----------------------------------------------------------------------------------

// An app with sources of sound and a model that the test controls.
struct App {
    struct Source {
        Fn<void(const AudioBlock &)>    block;
        Fn<void(const std::string &)>   lost;
        std::shared_ptr<void>           open;
        bool                            fails = false;
    };
    const TempFolder         dir;
    SettingsStore            settings{ dir / "settings.json" };
    std::array<Source, 2>    sources;
    std::vector<std::string> trashed;
    Result<std::string>      words = "Hello there.";
    bool                     slow  = false;  // The model does not answer.
    int                      runs = 0, running = 0, cancels = 0, changes = 0;
    std::vector<Meeting>     saved;
    std::optional<Meetings>  meetings;
    Subscription             on_change, on_saved;

    App() {
        ::setenv("CEX_HOME", dir.path.c_str(), 1);
        restart();
    }
    // The app ends in an orderly way, and starts again. The end of a process frees the lock of its meeting. Here, the old work must end first.
    void restart() {
        meetings.reset();
        CHECK(run_until([&] { return !running; }));
        meetings.emplace(settings, MeetingHost{
            .listen = [this](MeetingTrack t, Fn<void(const AudioBlock &)> block, Fn<void(const std::string &)> lost) -> Result<std::shared_ptr<void>> {
                auto & s = sources[std::to_underlying(t)];
                if (s.fails) return fail("No microphone");
                s.block = std::move(block), s.lost = std::move(lost);
                return std::shared_ptr<void>(&s, [](Source * x) { x->block = {}, x->lost = {}; });
            },
            .transcribe = [this](Pcm pcm, std::stop_token stop) { return transcribe(std::move(pcm), std::move(stop)); },
            .trash = [this](const std::string & path) -> Result<> { return trashed.push_back(path), remove_tree(path); },
        });
        on_change = meetings->changed.connect([this] { ++changes; });
        on_saved  = meetings->saved.connect([this](const Meeting & m) { saved.push_back(m); });
    }
    Task<Result<std::string>> transcribe(Pcm, std::stop_token stop) {
        ++runs, ++running;
        do co_await sleep(1ms);
        while (slow && !stop.stop_requested());
        --running;
        if (stop.stop_requested()) ++cancels;
        co_return stop.stop_requested() ? Result<std::string>(std::unexpected(kCancelled)) : words;
    }
    bool listens(MeetingTrack t) const { return static_cast<bool>(sources[std::to_underlying(t)].block); }
    void play(MeetingTrack t, std::span<const float> pcm) {
        for (; !pcm.empty(); pcm = pcm.subspan(std::min<size_t>(pcm.size(), 320))) {
            const auto block = pcm.first(std::min<size_t>(pcm.size(), 320));
            const auto level = level_of(block);
            sources[std::to_underlying(t)].block({ .pcm = block, .peak = level.peak, .rms = level.rms });
        }
    }
    bool wait_saved(size_t n = 1) { return run_until([&] { return saved.size() == n; }); }
    std::string reply(std::string words_of_request) {
        const auto r = wait_for(meeting_reply(*meetings, settings, std::move(words_of_request)));
        return r ? *r : "err " + r.error().message;
    }
};

TEST("meetings: start, words during the meeting, stop, and the next meeting") {
    App  app;
    auto & meetings = *app.meetings;
    float  you = 0, call = 0;
    const auto _    = meetings.level.connect([&](float a, float b) { you = std::max(you, a), call = std::max(call, b); });
    CHECK(!meetings.current() && !meetings.stop());
    const auto id = meetings.start({ .app = "Zoom" });
    CHECK(id && meetings.recording() && app.listens(kMic) && app.listens(kSystem) && meetings.current()->title.starts_with("Zoom call — ") && meetings.current()->title_source == TitleSource::call);
    CHECK_EQ(meetings.start().error().message, "meeting recorder is busy (recording)");
    app.play(kSystem, silence(1) + voice(6) + silence(1) + voice(1));
    app.play(kMic, silence(9));
    CHECK(run_until([&] { return meetings.current_lines().size() == 1; }) && meetings.recording() && call > .1f && you == 0);  // The text comes before the end.
    CHECK(meetings.current()->transcript == TranscriptKind::rolling);
    CHECK(meetings.stop() == *id && !app.listens(kMic) && !meetings.recording() && meetings.current()->status == MeetingStatus::transcribing && !meetings.stop());
    CHECK(app.wait_saved() && app.saved[0].id == *id && !meetings.current() && meetings.current_lines().empty());
    CHECK(run_until([&] { return meetings.list().size() == 1 && meetings.list()[0].status == MeetingStatus::complete; }) && meetings.library().lines(meetings.list()[0]).size() == 2);
    ::usleep(2000);  // Another id.
    CHECK(meetings.start({ .title = " Planning " }) && meetings.current()->title == "Planning" && meetings.current()->title_source == TitleSource::user);
}

TEST("meetings: pause, mute, and a dictation") {
    App app;
    CHECK(app.settings.update([](Settings & s) { s.meeting_exclude_dictation = true; }));
    auto & meetings = *app.meetings;
    CHECK(meetings.start());
    const auto play = [&] { app.play(kSystem, voice(1)), app.play(kMic, voice(1)); };
    play();
    meetings.pause(true);
    play();
    meetings.pause(false), meetings.mute(true);
    play();
    meetings.mute(false), meetings.dictation(true, true);
    play();
    meetings.dictation(true, false);
    play();
    CHECK(!meetings.paused() && !meetings.muted());
    const auto folder = meetings.current()->folder;
    CHECK(meetings.stop());
    CHECK(!run_until([&] { return app.runs > 0; }, .05));  // The dictation goes first.
    meetings.dictation(false, false);
    CHECK(app.wait_saved() && app.runs > 0);
    const auto sound = [&](std::string_view name) {  // Which seconds have sound?
        const auto  pcm = read_audio(folder + '/' + std::string(name)).value_or(std::vector<float>{});
        std::string out;
        for (size_t s = pcm.size() - pcm.size() % kSampleRate, i = pcm.size() % kSampleRate; s; s -= kSampleRate, i += kSampleRate) out += has_speech(std::span(pcm).subspan(i, kSampleRate)) ? 'x' : '-';
        return out;
    };
    CHECK_EQ(sound("system.wav"), "x-xxx");
    CHECK_EQ(sound("microphone.wav"), "x---x");
    CHECK(app.saved[0].system.gaps.empty() && app.saved[0].microphone.gaps.empty() && app.saved[0].microphone.warning.empty());
}

TEST("meetings: a dictation interrupts the model") {
    App app;
    app.slow = true;
    CHECK(app.meetings->start());
    app.play(kSystem, voice(1));
    CHECK(app.meetings->stop() && run_until([&] { return app.runs == 1; }));
    app.meetings->dictation(true, true);
    CHECK(run_until([&] { return app.cancels == 1; }) && !run_until([&] { return app.runs > 1; }, .05));
    app.slow = false;
    app.meetings->dictation(false, false);
    CHECK(app.wait_saved() && app.runs == 2 && app.meetings->library().lines(app.saved[0]).size() == 1);
}

TEST("meetings: missing sound") {
    App app;
    CHECK(app.meetings->start());
    app.play(kSystem, voice(1));
    app.play(kMic, voice(.02));
    CHECK(!run_until([] { return false; }, .35));
    app.play(kMic, voice(.02));
    CHECK(app.meetings->stop() && app.wait_saved());
    const auto & gaps = app.saved[0].microphone.gaps;
    CHECK(app.saved[0].system.gaps.empty() && gaps.size() == 1 && near(gaps[0].start_ms, 20, 30) && gaps[0].duration_ms >= 250);
}

TEST("meetings: sources that fail") {
    App app;
    app.sources[0].fails = app.sources[1].fails = true;
    CHECK(app.meetings->start().error().message == "No microphone" && !app.meetings->current() && list_folder(app.dir / "meetings").empty());
    app.sources[1].fails = false;
    CHECK(app.meetings->start() && app.meetings->current()->warning == "System audio tap unavailable; recording microphone track");
    app.sources[1].lost("The microphone stopped");
    CHECK(run_until([&] { return app.meetings->current()->warning == "The microphone stopped"; }));
    app.play(kMic, voice(1));
    CHECK(app.meetings->stop() && app.wait_saved() && app.saved[0].warning == "System audio was unavailable");
}

TEST("meetings: no model, and the end of the app") {
    App app;
    app.words = std::unexpected(kNoSpeechModel);
    CHECK(app.meetings->start());
    app.play(kMic, voice(1));
    CHECK(app.meetings->stop() && run_until([&] { return !app.meetings->current(); }) && app.saved.empty());
    CHECK(app.meetings->library().find("latest")->error == "1 meeting segment could not be transcribed (The transcription model is unavailable). Audio is saved in the meeting folder.");
    ::usleep(2000);
    CHECK(app.meetings->start());
    app.play(kMic, voice(1));
    const auto library = app.meetings->library();
    app.meetings.reset();
    const auto m = library.find("latest");
    CHECK(m && m->status == MeetingStatus::interrupted && !m->in_progress && m->microphone.samples >= kSampleRate && !app.listens(kMic));
}

// Puts the files of a recording into the library of the app as they are now. This is what a crash leaves.
std::string crash(const App & app, const MeetingRecording & r) {
    const std::string to = app.meetings->library().root + '/' + r.meeting().id;
    CHECK(make_folders(to));
    for (const auto & f : list_folder(r.meeting().folder))
        if (!f.name.starts_with('.')) CHECK(write_file(to + '/' + f.name, text_of(r.meeting().folder + '/' + f.name)));
    return to;
}
bool is(const App & app, size_t at, MeetingStatus status) { return at < app.meetings->list().size() && app.meetings->list()[at].status == status && !app.meetings->list()[at].in_progress; }

TEST("meetings: the transcript after a crash") {
    // The same sound two times: one recording ends, and the other one has a crash.
    const auto system = silence(1) + voice(7) + silence(1.5) + voice(2) + silence(1), mic = silence(9) + voice(1.2, .3, 510) + silence(.5);
    Take       whole, cut;
    for (Take * t : { &whole, &cut }) t->recording.add(kSystem, system), t->recording.add(kMic, mic);
    whole.recording.end(now_ms());
    whole.recognize(kSay("Hello there."));
    whole.finish();
    const auto part = cut.recording.next();
    cut.recording.done(Result<std::string>("A draft."), {});

    App               app;
    const std::string folder = crash(app, cut.recording), sound = text_of(folder + "/system.wav");
    CHECK(part && write_file(folder + "/system.wav", sound + 'x'));  // Half a sample.
    const auto before = app.meetings->library().load(folder);
    CHECK(before->status == MeetingStatus::interrupted && texts(app.meetings->library().lines(*before)) == "A draft." && app.changes == 0);

    app.meetings->recover();
    CHECK(run_until([&] { return is(app, 0, MeetingStatus::complete); }) && app.saved.empty() && !app.meetings->current());
    const Meeting m     = app.meetings->list()[0];
    const auto    lines = app.meetings->library().lines(m);
    CHECK(lines == whole.library.lines(whole.recording.meeting()) && lines.size() == 3);
    CHECK(m.title == "Sync" && m.system.samples == std::ssize(system) && m.microphone.samples == std::ssize(mic) && m.duration_ms == 12'500 && m.ended_at_ms == m.created_at_ms + 12'500);
    CHECK(m.error.empty() && m.warning.empty() && m.microphone.warning.empty() && text_of(m.export_path).contains("Hello there."));
    CHECK(!file_exists(folder + "/transcript.rolling.ndjson") && !file_exists(folder + "/.recovery"));
    CHECK(read_audio(folder + "/system.wav")->size() == system.size());

    // The next start of the app has nothing to do.
    const int runs = app.runs;
    app.restart();
    app.meetings->recover();
    CHECK(!run_until([&] { return app.runs > runs; }, .05));
}

TEST("meetings: readers do not stop the recovery") {
    App              app;
    std::atomic_bool ends = false;
    Take             t;
    t.recording.add(kSystem, voice(.5));
    const std::string folder = crash(app, t.recording);
    CHECK(write_file(folder + "/.writer", ""));
    std::vector<std::thread> readers;  // Each one takes the lock for a moment, again and again.
    for (int i = 0; i < 3; ++i) readers.emplace_back([&] {
        while (!ends) (void) MeetingLibrary{ .root = app.dir / "meetings", .exports = {} }.load(folder);
    });
    for (int i = 0; i < 20; ++i) {
        auto again = MeetingRecording::resume(*app.meetings->library().load(folder));
        CHECK(again && !MeetingRecording::resume(again->meeting()));  // Only one recording can have it.
        again->interrupt(now_ms());
    }
    ends = true;
    for (auto & r : readers) r.join();
}

TEST("meetings: the transcript after the end of the app") {
    App app;
    CHECK(app.meetings->start({ .app = "Zoom" }));
    app.play(kSystem, voice(7) + silence(1));
    app.play(kMic, silence(3) + voice(1));
    app.restart();
    CHECK(app.meetings->library().find("latest")->status == MeetingStatus::interrupted);
    app.meetings->recover();
    CHECK(run_until([&] { return is(app, 0, MeetingStatus::complete); }) && app.meetings->library().lines(app.meetings->list()[0]).size() == 2);
    CHECK(app.meetings->list()[0].app == "Zoom" && app.meetings->list()[0].duration_ms == 8000 && app.saved.empty());

    // The app ends again while it makes the transcript. This is not a crash, so the next start tries it again, as often as it wants.
    ::usleep(2000);
    CHECK(app.meetings->start());
    app.play(kSystem, voice(7) + silence(1) + voice(7));
    app.slow = true;
    for (int i = 0; i < 3; ++i) {
        const int runs = app.runs;
        app.restart();
        app.meetings->recover();
        CHECK(run_until([&] { return app.runs > runs; }) && app.meetings->library().find("latest")->status == MeetingStatus::transcribing && app.meetings->library().find("latest")->in_progress);
    }
    app.slow = false;
    CHECK(run_until([&] { return is(app, 0, MeetingStatus::complete); }) && app.meetings->library().lines(app.meetings->list()[0]).size() == 2);
}

TEST("meetings: an old meeting waits for everything else") {
    App  app;
    Take t;
    t.recording.add(kSystem, voice(7) + silence(1) + voice(2));
    const auto folder = crash(app, t.recording);
    const auto state  = [&] { return app.meetings->library().load(folder)->status; };

    // A dictation, before it and in the middle.
    app.slow = true;
    app.meetings->dictation(true, true);
    app.meetings->recover();
    CHECK(!run_until([&] { return app.runs > 0; }, .05));
    app.meetings->dictation(false, false);
    CHECK(run_until([&] { return app.runs == 1; }));
    app.meetings->dictation(true, true);
    CHECK(run_until([&] { return app.cancels == 1; }) && !run_until([&] { return app.runs > 1; }, .05) && state() == MeetingStatus::transcribing);
    app.meetings->dictation(false, false);
    CHECK(run_until([&] { return app.runs == 2; }));

    // A new recording starts at once. Its words come first, and the old meeting continues after it.
    ::usleep(2000);
    const auto id = app.meetings->start({ .title = "New" });
    CHECK(id && app.meetings->recording() && app.meetings->current()->id == *id);
    app.slow = false;
    app.play(kMic, voice(7) + silence(1));
    CHECK(run_until([&] { return app.meetings->current_lines().size() == 1; }) && app.meetings->current_lines()[0].track == kMic);
    CHECK(!run_until([&] { return state() == MeetingStatus::complete; }, .05));
    CHECK(app.meetings->stop() && app.wait_saved() && app.saved[0].id == *id);
    CHECK(run_until([&] { return is(app, 0, MeetingStatus::complete) && is(app, 1, MeetingStatus::complete); }) && app.saved.size() == 1);
    CHECK(app.meetings->list()[1].folder == folder && app.meetings->library().lines(app.meetings->list()[1]).size() == 2 && !app.meetings->current());
}

TEST("meetings: a transcript that never works") {
    const auto recorded = [](App & app, const std::vector<float> & sound) {
        Take t;
        ::usleep(2000);  // Another id.
        t.recording = *MeetingRecording::create(t.dir / "other", new_meeting({}));
        t.recording.add(kSystem, sound);
        return crash(app, t.recording);
    };
    // The app had a crash two times in this work. A third time does not help.
    App        app;
    const auto bad = recorded(app, voice(1)), good = recorded(app, voice(1)), empty = recorded(app, {});
    CHECK(write_file(bad + "/.recovery", "..") && write_file(good + "/.recovery", "."));
    const auto load = [&](const std::string & folder) { return *app.meetings->library().load(folder); };
    app.meetings->recover();
    CHECK(run_until([&] { return load(empty).status == MeetingStatus::failed; }) && app.runs == 1);
    CHECK(load(bad).status == MeetingStatus::interrupted && load(bad).error == "recovery did not finish" && load(good).status == MeetingStatus::complete);
    CHECK_EQ(load(empty).error, "No meeting audio was captured");
    for (const auto & folder : { bad, good, empty }) CHECK(!file_exists(folder + "/.recovery"));

    // Without a model, the meeting waits for the next start.
    const auto later = recorded(app, voice(1));
    app.words        = std::unexpected(kNoSpeechModel);
    app.meetings->recover();
    CHECK(run_until([&] { return app.runs == 2; }) && run_until([&] { return !load(later).in_progress; }));
    CHECK(load(later).status == MeetingStatus::interrupted && load(later).error.empty() && !file_exists(later + "/.recovery"));
    app.words = "Hello there.";
    app.restart();
    app.meetings->recover();
    CHECK(run_until([&] { return load(later).status == MeetingStatus::complete; }) && app.runs == 3);
}

TEST("meetings: the names of the voices, and the library") {
    App    app;
    auto & meetings = *app.meetings;
    const auto id = meetings.start({ .title = "Interview" });
    CHECK(id && meetings.recording() && !meetings.start());
    app.play(kSystem, voice(2));
    CHECK(meetings.stop() && app.wait_saved());
    CHECK(app.saved[0].title == "Interview" && app.saved[0].label(line(kSystem, 0, 1, "")) == "Them");

    ::usleep(2000);
    CHECK(meetings.start());
    meetings.look({ .people = { { "U1", "Me", true }, { "U2", "Dana" } }, .at = Clock::now() });
    app.play(kSystem, voice(1));
    CHECK(meetings.stop() && app.wait_saved(2) && app.saved[1].speakers == std::vector{ MeetingSpeaker{ "s1", "Dana", NameSource::call_app } });
    CHECK(app.settings.update([](Settings & s) { s.meetings_speaker_names = false; }));
    ::usleep(2000);
    CHECK(meetings.start());
    meetings.look({ .people = { { "U1", "Me", true }, { "U2", "Dana" } }, .at = Clock::now() });
    app.play(kSystem, voice(1));
    CHECK(meetings.stop() && app.wait_saved(3) && app.saved[2].speakers.empty());

    CHECK(run_until([&] { return meetings.list().size() == 3; }));
    CHECK(wait_for(meetings.edit([&](const MeetingLibrary & l) { return l.rename(*id, "Talk"); }))->title == "Talk" && run_until([&] { return meetings.list()[2].title == "Talk"; }));
    CHECK(wait_for(meetings.search("talk")).size() == 1 && wait_for(meetings.search("hello")).size() == 3 && wait_for(meetings.search("hello", 1)).size() == 1);
    CHECK(!meetings.remove("9") && meetings.remove(*id) && meetings.list().size() == 2 && wait_for(meetings.search("talk")).empty() && app.trashed.size() == 2);

    // The setting for old meetings.
    save(meetings.library(), { .id = "old", .created_at_ms = now_ms() - 8 * kDay }, {});
    save(meetings.library(), { .id = "older", .created_at_ms = now_ms() - 9 * kDay, .retention_applies = false }, {});
    meetings.refresh();
    CHECK(run_until([&] { return meetings.list().size() == 3; }) && meetings.list()[2].id == "older" && !file_exists(app.dir / "meetings/old"));

    // The Markdown file goes away with an old meeting, but not from a folder that the user selected. The Trash command takes both.
    const auto old = [&](const std::string & id) { return save(meetings.library(), { .id = id, .created_at_ms = now_ms() - 8 * kDay }, {}).export_path; };
    const auto own = old("own");
    CHECK(app.settings.update([&](Settings & s) { s.meetings_output_folder = app.dir / "notes"; }));
    const auto notes = old("notes");
    CHECK(file_exists(own) && notes.starts_with(app.dir / "notes/"));
    meetings.refresh();
    CHECK(run_until([&] { return !file_exists(own); }) && !file_exists(app.dir / "meetings/notes") && !file_exists(app.dir / "meetings/own") && file_exists(notes));
    CHECK(app.settings.update([&](Settings & s) { s.meetings_retention = Retention::forever; }));
    const auto kept = old("kept");
    meetings.refresh();
    CHECK(run_until([&] { return std::ranges::contains(meetings.list(), "kept", &Meeting::id); }) && file_exists(kept) && meetings.remove("kept") && !file_exists(kept));
}

// A model that answers with its options and the length of the sound.
struct FakeModel final : Recognizer {
    SpeechInfo         about;
    const SpeechInfo & info() const override { return about; }
    Result<Transcript> run(std::span<const float> pcm, const SpeechOptions & o, std::stop_token) override {
        std::string text = o.language.empty() ? "" : o.language + ' ';
        for (const auto & term : o.vocabulary) text += term.text + ' ';
        return Transcript{ .text = std::format("{}{} seconds.", text, (pcm.size() - 6400) / kSampleRate) };
    }
    Result<>                           begin(const SpeechOptions &) override { return {}; }
    Result<std::optional<std::string>> feed(std::span<const float>, std::stop_token) override { return std::nullopt; }
    Result<Transcript>                 finish(std::stop_token) override { return {}; }
    void                               reset() override {}
};
// A Mac without a microphone.
struct NoInputs final : InputHardware {
    Inputs                inputs() override { return {}; }
    Result<Open>          open(const std::string & uid, Fn<void()>, Fn<void()>) override { return fail("no device {}", uid); }
    std::shared_ptr<void> watch(Fn<void()>) override { return nullptr; }
};

TEST("meetings: the host with the model and the microphone of the app") {
    static constexpr EngineLibrary kEngine{ .open = [](const LoadOptions &) -> Result<std::unique_ptr<Recognizer>> { return std::make_unique<FakeModel>(); }, .transcribe_file = nullptr };
    App                            app;  // Only its folder and its settings.
    Speech                         speech([] -> Result<const EngineLibrary *> { return &kEngine; });
    Microphone                     microphone(std::make_unique<NoInputs>());
    SpeechOptions                  options{ .language = "de", .vocabulary = {} };
    bool                           installed = false;
    const auto                     host      = system_meeting_host(microphone, speech, [&] { if (installed) speech.load({ .path = "model" }); }, [&] { return options; });
    const auto                     hear      = [&] { return wait_for(host.transcribe(std::make_shared<const std::vector<float>>(voice(2)), {})); };
    CHECK(hear() == std::unexpected(kNoSpeechModel));
    installed = true;
    CHECK(hear() == "de 2 seconds.");  // The app freed the model. It starts again.
    options = { .language = "fr", .vocabulary = { SpeechTerm{ .text = "Cex", .sounds_like = {} } } };
    CHECK(hear() == "fr Cex 2 seconds.");  // The next part gets the new settings.

    std::string why;
    const auto  sound = host.listen(kMic, [](const AudioBlock &) {}, [&](const std::string & e) { why = e; });
    CHECK(sound && run_until([&] { return !why.empty(); }));
    CHECK_EQ(why, "No microphone input");
}

TEST("meetings: the control commands") {
    App app;
    CHECK(app.reply("") == "state=idle id=none enabled=false" && app.reply("status --json") == R"({"state":"idle"})" && app.reply("stop") == "ok No meeting is recording");
    CHECK(app.reply("show").starts_with("err no recorded meetings") && app.reply("search") == "err missing search query" && app.reply("what").starts_with("err usage: meeting [status|start"));
    const auto started = app.reply("start Weekly sync");
    const auto id      = app.meetings->current()->id;
    CHECK(started == "ok recording id=" + id && app.reply("start") == "ok Already recording \"Weekly sync\"" && app.reply("status") == "state=recording id=" + id + " enabled=false");
    CHECK(app.reply("--json").starts_with(R"({"state":"recording","id":")" + id + R"(","title":"Weekly sync","elapsed_seconds":0,"started_at_ms":)"));
    CHECK(app.reply("stop 9") == std::format("err mismatch: the meeting recording is {}, not 9", id));
    app.play(kMic, voice(1));
    CHECK(app.reply("stop " + id) == std::format("ok stopped id={} state=transcribing", id));
    CHECK(app.reply("stop") == "ok The meeting is already transcribing" && app.reply("start").starts_with("err busy: ") && app.wait_saved());
    CHECK(app.reply("list").contains(" — Weekly sync\n") && app.reply("list x").starts_with("err usage: ") && app.reply("show").contains("Hello there.") && app.reply("show --json").contains(R"("text":"Hello there.")"));
    CHECK(app.reply("search hello") == std::format("{} [00:00] Weekly sync — You: Hello there.\n", id) && app.reply("search nothing --json") == "[]\n");
}

// --- The programs for agents and for the command line -------------------------------------------------------

struct Shelf {
    const TempFolder     dir;
    const MeetingLibrary library{ .root = dir / "meetings", .exports = dir / "exports" };
    const std::string    id = "1765731600000";
    Shelf() {
        save(library,
             { .id = id, .title = "Launch Review", .created_at_ms = 1'765'731'600'000, .created_tz_offset_secs = 0, .duration_ms = 65'000, .app = "Zoom",
               .notes = MeetingNotes{ "Launch Review", "Ship the checklist on Friday." }, .chapters = { { "Kickoff", "Scope and owners.", 0 }, { "Rollout", "Phased launch.", 30'000 } } },
             { line(kMic, 0, 12'000, "Welcome to the Quarterly launch review."), line(kSystem, 14'000, 32'000, "We will ship the rollout on Friday.") });
    }
};

TEST("mcp: messages, errors, and tools") {
    const TempFolder dir;
    const McpServer  server({ .root = dir.path });
    const auto       ask = [&](std::string_view message) { return server.answer(message, 1'000'000); };
    constexpr std::pair<std::string_view, std::string_view> kCases[] = {
        { R"({"jsonrpc":"2.0","method":"notifications/initialized"})", "" },
        { "  ", "" },
        { R"({"id":2,"method":"ping"})", R"({"jsonrpc":"2.0","id":2,"result":{}})" },
        { R"({"id":"a","method":"ping"})", R"({"jsonrpc":"2.0","id":"a","result":{}})" },
        { "{not json", R"({"jsonrpc":"2.0","id":null,"error":{"code":-32700,"message":"Parse error"}})" },
        { R"({"id":[],"method":"ping"})", R"({"jsonrpc":"2.0","id":null,"error":{"code":-32600,"message":"Invalid Request: id must be string, number, or null"}})" },
        { R"({"id":4,"method":"x/y"})", R"({"jsonrpc":"2.0","id":4,"error":{"code":-32601,"message":"Method not found: x/y"}})" },
        { R"({"id":5})", R"({"jsonrpc":"2.0","id":5,"error":{"code":-32602,"message":"Invalid params: missing method"}})" },
        { R"({"id":6,"method":"tools/call"})", R"({"jsonrpc":"2.0","id":6,"error":{"code":-32602,"message":"Invalid params: missing params"}})" },
        { R"({"id":7,"method":"tools/call","params":{"name":"x"}})", R"({"jsonrpc":"2.0","id":7,"error":{"code":-32602,"message":"Unknown tool: x"}})" },
        { R"({"id":8,"method":"resources/read","params":{"uri":"https://example.com/x"}})", R"({"jsonrpc":"2.0","id":8,"error":{"code":-32002,"message":"unknown resource https://example.com/x"}})" },
        { R"({"id":9,"method":"resources/list"})", R"({"jsonrpc":"2.0","id":9,"result":{"resources":[]}})" },
    };
    for (const auto & [message, reply] : kCases) CHECK_EQ(ask(message), reply);
    CHECK(ask(R"({"id":1,"method":"initialize"})").contains(R"("protocolVersion":"2024-11-05")"));
    CHECK_EQ(ask(R"({"id":1,"method":"initialize","params":{"protocolVersion":"2025-03-26"}})"),
             std::format(R"({{"jsonrpc":"2.0","id":1,"result":{{"protocolVersion":"2025-03-26","capabilities":{{"tools":{{}},"resources":{{}}}},"serverInfo":{{"name":"cex-meetings","version":"{}","title":"Cex Meetings"}}}}}})", kVersion));
    const auto tools = json::parse(ask(R"({"id":3,"method":"tools/list"})"));
    CHECK_EQ(join(*tools->find("result")->find("tools")->array() | std::views::transform([](const json::Value & t) { return std::string(t.str("name")); }), " "),
             "list_meetings search_transcripts get_transcript get_meeting_notes get_chapters");
}

TEST("mcp: lines") {
    McpServer         server({ .root = "/nothing" });
    const std::string ping = R"({"id":1,"method":"ping"})", pong = "{\"jsonrpc\":\"2.0\",\"id\":1,\"result\":{}}\n";
    CHECK(server.feed(ping.substr(0, 9)).empty() && server.feed(ping.substr(9) + "\r").empty() && server.feed("\n\r\n" + ping) == pong && server.feed("", true) == pong && server.feed("", true).empty());
    CHECK(server.feed(std::string(1 << 20, 'x')).empty() && server.feed("yy\n" + ping + "\n") == R"({"jsonrpc":"2.0","id":null,"error":{"code":-32700,"message":"Parse error: line too long"}})" "\n" + pong);
    CHECK(server.feed("\xFF\xFE\n" + ping + "\n") == R"({"jsonrpc":"2.0","id":null,"error":{"code":-32700,"message":"Parse error"}})" "\n" + pong);
    CHECK(server.feed(std::string((1 << 20) + 1, 'x'), true).empty());  // No answer without the end of the line.
}

TEST("mcp: the tools read a meeting") {
    const Shelf shelf;
    const auto  call = [&](std::string_view tool, std::string_view arguments) {
        const auto reply = json::parse(McpServer(shelf.library).answer(std::format(R"({{"id":1,"method":"tools/call","params":{{"name":"{}","arguments":{}}}}})", tool, arguments), 1'765'731'700'000));
        const auto * result = reply->find("result");
        return (result->flag("isError", false) ? "error: " : "") + std::string((*result->find("content")->array())[0].str("text"));
    };
    const std::string about = "2025-12-14 5:00 PM · 01:05 · complete · final transcript", id = shelf.id;
    CHECK_EQ(call("list_meetings", "{}"), std::format("1 of 1 meetings, newest first:\n- {} · \"Launch Review\" · {} (2 turns) · participants: You, Them · notes: yes\n", id, about));
    constexpr std::pair<std::string_view, bool> kLists[] = {
        { R"({"query":"zoom launch"})", true }, { R"({"query":"other"})", false },                     { R"({"since":"2025-12-14"})", true },
        { R"({"until":"2025-12-14"})", true },  { R"({"since":"2025-12-14T17:01:06Z"})", false },      { R"({"until":"2025-12-14T18:00+01:00"})", false },
        { R"({"since":"1h"})", true },          { R"({"since":"1m"})", true },                         { R"({"since":"now"})", false },
        { R"({"until":"yesterday"})", false },  { R"({"since":"today","until":"today"})", true },      { R"({"since":null,"limit":"1"})", true },
    };
    for (const auto & [arguments, found] : kLists) CHECK_EQ(call("list_meetings", arguments).starts_with("1 of 1"), found);

    CHECK_EQ(call("search_transcripts", R"({"query":"quarterly"})"),
             std::format("1 matching passages for \"quarterly\" in 1 meetings (stemmed, fuzzy; quote words for exact phrases).\n"
                         "[1] {} \"Launch Review\" · 00:00 · You · score 1042\n    hit: Welcome to the **Quarterly** launch review.\n\n"
                         "Read around a hit with get_transcript(meeting_id, start=\"mm:ss\" a minute before).\n", id));
    CHECK(call("search_transcripts", R"({"query":"quarterly","meeting_id":"1765","since":"2099-01-01"})").starts_with("0 matching passages for \"quarterly\" in 0 meetings"));
    CHECK_EQ(call("get_transcript", R"({"meeting_id":"latest"})"),
             std::format("{} \"Launch Review\" · {}\nShowing 00:00–00:32:\n[00:00] You: Welcome to the Quarterly launch review.\n"
                         "[00:14] Them: We will ship the rollout on Friday.\n(end of range)\n", id, about));
    CHECK(call("get_transcript", R"({"meeting_id":"latest","max_chars":1})").ends_with("next_cursor: 1 (more follows; call get_transcript again with this cursor and the same filters)\n"));
    CHECK(call("get_transcript", R"({"meeting_id":"latest","cursor":1,"speaker":"them"})").ends_with("(end of range)\n"));
    CHECK(call("get_transcript", R"({"meeting_id":"latest","speaker":"me"})").contains("(You only):\n"));
    CHECK(!call("get_transcript", R"({"meeting_id":"latest","from":"13s","to":"1:00"})").contains("Welcome"));
    CHECK(call("get_transcript", R"({"meeting_id":"latest","start":40})").ends_with("No transcript entries in this range.\n"));
    for (const char * start : { "null", "\"\\t1 s\"", "1.5", "\"0.05 m\"", "\"0.001H\"" }) {
        const auto text = call("get_transcript", std::format(R"({{"meeting_id":"latest","start":{}}})", start));
        CHECK(!text.starts_with("error") && text.contains("Welcome") && text.contains("rollout"));
    }
    CHECK(call("get_meeting_notes", R"({"meeting_id":"latest"})").contains("Title: Launch Review\nSummary: Ship the checklist on Friday.\n"));
    CHECK(call("get_chapters", R"({"meeting_id":"latest"})").contains("2 chapters:\n1. 00:00–00:30 · Kickoff\n   Scope and owners.\n2. 00:30–01:05 · Rollout\n   Phased launch.\n"));

    constexpr std::tuple<std::string_view, std::string_view, std::string_view> kErrors[] = {
        { "search_transcripts", R"({"query":"hi","since":12345})", "Expected a string for \"since\"." },
        { "search_transcripts", R"({"query":"hi","since":"2025-13-01"})", "Could not read the time \"2025-13-01\"." },
        { "search_transcripts", R"({"query":" "})", "The search query has no words." },
        { "search_transcripts", "{}", "Missing required argument: query" },
        { "list_meetings", R"({"since":"2026-01-02","until":"2026-01-01"})", "since must be earlier than until" },
        { "get_transcript", R"({"meeting_id":"m1","start":"0:10","from":"0:20"})", "Give either start or from, not both." },
        { "get_transcript", R"({"meeting_id":"m1"})", "meeting 'm1' not found" },
        { "get_transcript", R"({"meeting_id":"latest","start":"1:00","end":"0:30"})", "The range start 01:00 must be earlier than its end 00:30." },
        { "get_transcript", R"({"meeting_id":"latest","start":"9:00"})", "The range starts at 09:00, after the meeting's end at 01:05." },
        { "get_transcript", R"({"meeting_id":"latest","start":"soon"})", "Could not read the offset \"soon\"; use mm:ss, h:mm:ss, or seconds." },
        { "get_transcript", R"({"meeting_id":"latest","start":"1e1"})", "Could not read the offset \"1e1\"; use mm:ss, h:mm:ss, or seconds." },
        { "get_transcript", R"({"meeting_id":"latest","start":"0x1"})", "Could not read the offset \"0x1\"; use mm:ss, h:mm:ss, or seconds." },
        { "get_transcript", R"({"meeting_id":"latest","speaker":"Bo"})", "Unknown speaker \"bo\"; use \"you\", \"them\", or \"all\"." },
        { "get_transcript", R"({"meeting_id":"latest","cursor":"x"})", "Invalid cursor; pass next_cursor from the previous call." },
    };
    for (const auto & [tool, arguments, error] : kErrors) CHECK_EQ(call(tool, arguments), "error: " + std::string(error));
}

TEST("damaged files and messages") {
    const Shelf   shelf;
    const auto    folder = shelf.library.root + '/' + shelf.id;
    const Meeting m      = *shelf.library.find(shelf.id);
    auto          active = m;
    active.status = MeetingStatus::recording, active.duration_ms.reset(), active.system.samples = 480'000, active.system.gaps = { { 5, 10 } }, active.speakers = { { "s1", "Bo", NameSource::user } };
    const std::string inputs[] = {
        to_json(active), text_of(folder + "/transcript.ndjson"),
        R"({"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"get_transcript","arguments":{"meeting_id":"latest","start":"0:05","end":"1.5h","cursor":"1","max_chars":99}}})",
        R"({"id":2,"method":"tools/call","params":{"name":"search_transcripts","arguments":{"query":"\"ship\" friday","since":"2025-12-14T10:00:00.5+01:00","until":"9d","limit":3}}})",
    };
    const auto damage = [](std::string text) {
        const auto at = [&] { return rng()() % text.size(); };
        for (unsigned n = rng()() % 3 + 1; n > 0 && !text.empty(); --n) switch (rng()() % 5) {
            case 0: text[at()] = static_cast<char>(rng()()); break;
            case 1: text.erase(at(), rng()() % 9 + 1); break;
            case 2: text.insert(at(), text.substr(at(), 20)); break;
            case 3: text.insert(at(), std::string(rng()() % 25, "09-e.\"{"[rng()() % 8])); break;
            default: text.resize(at()); break;
        }
        return text;
    };
    const McpServer server(shelf.library);
    for (int i = 0; i < 4000; ++i) {
        CHECK(write_file(folder + "/manifest.json", i % 4 ? inputs[0] : damage(inputs[0])));
        if (i % 4 == 0) {
            const auto damaged = shelf.library.load(folder);
            if (damaged) (void) meeting_document(*damaged, shelf.library.lines(*damaged)), (void) meeting_list(shelf.library, true, 5);
        } else if (i % 4 == 1) {
            const auto lines = parse_lines(damage(inputs[1]));
            (void) (meeting_srt(m, lines) + meeting_vtt(m, lines));
        } else {
            const auto reply = server.answer(damage(inputs[i % 4]), 1'765'731'700'000);
            CHECK(reply.empty() || json::parse(reply));
        }
    }
}

TEST("commands") {
    const Shelf shelf;
    const auto  open = [](const LoadOptions & o) -> Result<std::unique_ptr<Recognizer>> {
        if (o.path == "bad") return fail("no such file");
        return std::make_unique<FakeModel>();
    };
    const auto run = [&](const std::vector<std::string_view> & args) { return meetings_command({ .library = shelf.library, .open_model = open, .trash = remove_tree }, args); };
    const std::string all = "list|show|search|transcribe-tracks|import|import-hex|speaker|rename|delete|prompt|mcp";
    struct {
        std::string_view words;  // With "+" for a space in a word.
        int              code;
        std::string      text;
    } const kCases[] = {
        { "", 2, "usage: cex --meetings <" + all + "> [options]" },
        { "what", 2, "error: unknown --meetings subcommand 'what' (expected " + all + ")" },
        { "list --what", 2, "error: unknown --meetings option '--what'" },
        { "list --limit", 2, "error: --limit requires N" },
        { "list --limit 501", 2, "error: --limit must be 1..500" },
        { "list --limit 1e1", 2, "error: --limit must be 1..500" },
        { "list --since soon", 2, "error: invalid --since time 'soon' (for example 3d, yesterday, or 2026-12-28)" },
        { "list --until", 2, "error: --until requires TIME" },
        { "show --from 1:99", 2, "error: invalid --from offset '1:99'" },
        { "search", 2, "error: --meetings search requires a query string" },
        { "import", 2, "error: usage: --meetings import <audio> [--title T]" },
        { "transcribe-tracks", 2, "error: --meetings transcribe-tracks requires --system WAV and/or --mic WAV" },
        { "speaker latest s1", 2, "error: usage: --meetings speaker <id|latest> <s1|new> <name>" },
        { "rename latest", 2, "error: usage: --meetings rename <id|latest> <new-title>" },
        { "delete", 2, "error: usage: --meetings delete <id>" },
        { "mcp --db x", 2, "error: unknown mcp argument '--db' (expected --meetings-dir PATH)" },
        { "show 9", 1, "error: meeting '9' not found" },
        { "import /nothing.wav", 1, "error: failed to read WAV file: /nothing.wav" },
        { "import /nothing.m4a", 1, "error: could not decode audio file '/nothing.m4a'" },
        { "import-hex", 1, "error: could not locate Hex data directory; pass a meetings directory path" },
        { "import-hex /etc/hosts", 1, "error: could not read /etc/hosts" },
        { "list --meetings-dir /nothing", 0, "No recorded meetings." },
        { "list --since 1h", 0, "No recorded meetings." },
        { "list --since 2025-12-14T17:01:06Z", 0, "No recorded meetings." },  // The meeting ends one second before.
        { "list --until 2025-12-14T17:00Z", 0, "No recorded meetings." },
        { "list --since 2025-12-14T17:01:05Z --until 2025-12-15T17:00Z --limit +5+", 0, shelf.id + "  2025-12-14 5:00 PM (01:05) · Zoom — Launch Review" },
        { "search nothing", 0, "No matching meeting passages." },
        { "search checklists --limit 1", 0, shelf.id + " [00:00] Launch Review — Summary: Launch Review Zoom Ship the checklist on Friday." },
        { "search quarterli --no-fuzzy", 0, "No matching meeting passages." },
        { "search friday --meeting 9", 0, "No matching meeting passages." },
        { "show --srt --from 13", 0, "1\n00:00:14,000 --> 00:00:32,000\nThem: We will ship the rollout on Friday." },
        { "show --json --to 0:13", 0,
          R"({"id":"1765731600000","title":"Launch Review","status":"complete","source":"final","created_at_ms":1765731600000,"duration_ms":65000,"app":"Zoom","summary":"Ship the checklist on Friday.",)"
          R"("turns":[{"speaker":"You","source":"microphone","start_ms":0,"end_ms":12000,"text":"Welcome to the Quarterly launch review."}]})" },
        { "list --json", 0,
          R"([{"id":"1765731600000","title":"Launch Review","status":"complete","in_progress":false,"created_at_ms":1765731600000,"duration_ms":65000,)"
          R"("app":"Zoom","transcript_source":"final","lines":2}])" },
        { "list", 0, shelf.id + "  2025-12-14 5:00 PM (01:05) · Zoom — Launch Review" },
        { "speaker latest new Dana+Li", 0, "speaker s1 updated on " + shelf.id },
        { "speaker latest s1 you", 1, "error: invalid or reserved speaker name" },
        { "rename latest Big+launch", 0, "renamed " + shelf.id + ": Big launch" },
        { "prompt", 0, "Read local meeting \"Big launch\" with `cex --meetings show 1765731600000` or search it with `cex --meetings search \"<topic>\" --meeting 1765731600000`." },
    };
    for (const auto & c : kCases) {
        std::vector<std::string> words;
        for (const auto w : split_words(c.words)) words.push_back(replace_all(w, "+", " "));
        const auto r = run(words | std::ranges::to<std::vector<std::string_view>>());
        CHECK_EQ(r.code, c.code);
        CHECK_EQ(r.code ? r.err : r.out, c.text + '\n');
        CHECK(r.code ? r.out.empty() : r.err.empty());
    }

    const std::string a = shelf.dir / "a.wav", b = shelf.dir / "b.wav";
    CHECK(write_wav(a, voice(3)) && write_wav(b, silence(4) + voice(1)));
    CHECK_EQ(run({ "import", a, "--model", "bad" }).err, "error: model load failed: no such file\n");
    CHECK(shelf.library.list().size() == 1);  // No folder stays after an error.
    const auto tracks = run({ "transcribe-tracks", "--system", a, "--mic", b, "--app", "Zoom", "--title", "Two", "--json" });
    CHECK(tracks.code == 0 && tracks.out.contains(R"("title":"Two","status":"complete")") && tracks.out.contains(R"("speaker":"Them","source":"system","start_ms":0,)") && tracks.out.contains("3 seconds."));
    ::usleep(2000);
    const auto import = run({ "import", a, "--no-model" });
    const auto m      = shelf.library.find("latest");
    CHECK_EQ(import.out, std::format("saved {} (1 lines, echo_suppressed=0): {}\n", m->id, m->folder));
    CHECK(m->imported && shelf.library.lines(*m)[0].text.starts_with("Remote speech (00:00-00:0"));
    CHECK(run({ "delete", m->id }).out == "trashed " + m->id + "\n" && shelf.library.list().size() == 2);
    CHECK(run({ "import-hex", shelf.library.root, "--meetings-dir", shelf.dir / "copy", "--export-dir", "" }).out == "imported=2 skipped=0\n");
}

}  // namespace cex
