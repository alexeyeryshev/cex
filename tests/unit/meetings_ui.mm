#include "fake_calls.hpp"
#include "main_window.hpp"
#include "meetings_ui/meetings_pane.hpp"
#include "system/clipboard.hpp"

#include <set>

namespace cex {
using namespace ui;

namespace {

// The recordings in the pictures of Hex 4. The clock stands still at 4:57 PM.
constexpr int64_t kNow = 1'798'477'070'000;

Meeting meeting(std::string id, std::string title, std::string app, int64_t created_at_ms, int64_t duration_ms) {
    return {
        .id = id, .title = std::move(title), .status = MeetingStatus::complete, .created_at_ms = created_at_ms, .created_tz_offset_secs = 0, .duration_ms = duration_ms,
        .app = std::move(app), .retention_applies = false, .speakers = { { "s1", "Alex" } },
    };
}
MeetingLine line(MeetingTrack track, int64_t from, int64_t to, std::string text) { return { track, from, to, std::move(text), track == MeetingTrack::system ? "s1" : "" }; }

struct PageTest {
    std::set<Permission>     missing;
    std::vector<Permission>  asked;
    std::vector<std::string> files;  // That the Finder shows.
    std::weak_ptr<int>       watch;
    int64_t                  now = kNow;
    FakeMac                  mac;
    Pane *                   page = nullptr;
    TestWindow               w;
    Stage &                  stage = w.stage;

    using Before = std::function<void(PageTest &)>;
    explicit PageTest(const Before & before = demo, const TestLook & look = {})
        : w({ { Tab::meetings, [this](TestWindow &) { return make(); } } }, look, [&](TestWindow &) { before(*this); }) {
        CHECK(wait([this] { return ready(); }));
    }
    // The page knows the meetings, and the reader shows the words of one. Before them, the heading is the last text.
    [[nodiscard]] bool ready() {
        if (mac.meetings.library().list().empty()) return shows("Enable Meetings") || shows("Start recording");
        const auto all = texts();
        return std::ranges::contains(w.stage.ui().nodes(), "row", &AxNode::role) && (all.empty() || (all.back() != "Transcript" && all.back() != "Loading transcript…"));
    }
    std::unique_ptr<Pane> make() {
        auto made = std::make_unique<MeetingsPane>(mac.settings, mac.meetings, mac.calls, actions());
        page      = made.get();
        return made;
    }
    MeetingsActions actions() {
        return {
            .granted = [this](Permission p) { return !missing.contains(p); },
            .allow   = [this](Permission p) { asked.push_back(p); },
            .watch   = [this] { const auto held = std::make_shared<int>(); return watch = held, held; },
            .reveal  = [this](const std::string & path) { files.push_back(path); },
            .now_ms  = [this] { return now; },
        };
    }
    void add(Meeting m, std::span<const MeetingLine> lines) {
        const MeetingLibrary library = mac.meetings.library();
        m.folder                     = library.root + "/" + m.id;
        CHECK(make_folders(m.folder) && library.publish(m, lines));
    }
    static void demo(PageTest & t) {
        const MeetingLine first[] = {
            line(MeetingTrack::system, 4000, 9200, "Did the unmuted CoreAudio Process Tap stay glitch-free across route switches?"),
            line(MeetingTrack::microphone, 10'100, 17'400, "Yes, the real-time callback writes into the lock-free SPSC ring with zero allocations."),
            line(MeetingTrack::system, 18'500, 25'000, "Nice. And how did the 20 millisecond dB echo envelope handle laptop speaker bleed?"),
            line(MeetingTrack::microphone, 25'800, 33'600, "It suppressed pure bleed at a 120 millisecond acoustic lag while preserving double-talk bursts."),
        };
        const MeetingLine second[] = {
            { MeetingTrack::system, 2000, 8400, "Warm incremental checks finished in under one second across eight meeting modules.", "" },
            line(MeetingTrack::microphone, 9000, 15'200, "And active dictation immediately preempts any queued background meeting chunk."),
        };
        t.add(meeting("2026-12-28T16-27-50Z-1", "Process Tap & Echo Envelope Review", "Slack huddles", kNow - 1'800'000, 1'110'000), first);
        t.add(meeting("2026-12-27T18-11-10Z-1", "Blood Store Incremental Edit Sync", "Zoom", kNow - 82'000'000, 1'480'000), second);
    }
    // The transcript of the selected meeting, as the page shows it.
    [[nodiscard]] std::vector<std::string> texts() {
        std::vector<std::string> out;
        for (const AxNode & n : w.stage.ui().nodes())
            if (n.role == "text") out.push_back(n.label);
        return out;
    }
    [[nodiscard]] bool shows(std::string_view label) const { return w.stage.find(label) != nullptr; }
    [[nodiscard]] bool selected(std::string_view title) const { return w.stage.find(title) && w.stage.find(title)->value == "1"; }
    [[nodiscard]] Meeting first() const { return mac.meetings.library().list().at(0); }
    // Clicks with the pointer. `press` does not test if something is above the control.
    void click(std::string_view label) {
        if (const AxNode * n = w.stage.find(label); CHECK(n)) w.stage.click(n->rect.center());
    }
    // Lets the other threads work until the condition is true.
    bool wait(const std::function<bool()> & done) {
        return run_until([&] { return w.refresh(), done(); });
    }
};

}  // namespace

TEST("the page looks like the pictures of Hex 4") {
    for (const bool dark : { true, false }) {
        const TestLook look{ .dark = dark };
        const auto     show = [&](PageTest & t, std::string_view name) { t.w.picture(std::format("page-{}-{}", name, dark ? "dark" : "light")); };
        {
            PageTest t(PageTest::demo, look);
            show(t, "list");
            CHECK_EQ(t.stage.find("Process Tap & Echo Envelope Review")->value, "1");
            t.stage.press("Move to Trash");
            show(t, "confirm");
            t.stage.press("Cancel");
            t.stage.press("Rename");
            show(t, "rename");
            t.stage.press("Cancel");
            t.stage.press("Settings");
            t.stage.advance(1);
            show(t, "settings");
        }
        {
            PageTest t(PageTest::demo, look);
            t.stage.press("Search meetings");
            t.stage.type("echo");
            CHECK(t.wait([&] { return !t.stage.find("Blood Store Incremental Edit Sync"); }));
            show(t, "search");
        }
        {
            PageTest t(PageTest::demo, look);
            t.mac.users.f({ *call_of_app(kSlackKey) });
            t.mac.wait(20s);
            t.w.refresh();
            show(t, "offer");
            t.stage.press("Record");
            t.now = t.mac.meetings.current()->created_at_ms + 138'000;
            CHECK(t.wait([&] { return t.mac.meetings.list().size() == 3; }));
            show(t, "recording");
        }
        {
            PageTest t([](PageTest & p) { p.mac.set([](Settings & s) { s.meetings_enabled = false; }), p.missing = { Permission::system_audio, Permission::calendar }; }, look);
            show(t, "setup");
            t.stage.press("Enable Meetings");
            show(t, "empty");
        }
    }
}

TEST("the first page asks for the permissions and turns the feature on") {
    PageTest t([](PageTest & p) {
        p.mac.set([](Settings & s) { s.meetings_enabled = false; });
        p.missing = { Permission::system_audio, Permission::calendar };
    });
    CHECK(!t.shows("Recordings") && !t.watch.expired());
    CHECK(t.stage.press("Allow") && t.asked == std::vector{ Permission::system_audio });
    t.missing.erase(Permission::system_audio);
    t.w.refresh();
    CHECK(t.stage.press("Allow") && t.asked.back() == Permission::calendar);
    CHECK(t.stage.press("When a call starts: Record") && t.mac.settings->meetings_policy == MeetingPolicy::always_record);

    t.mac.microphone = false;
    CHECK(t.stage.press("Record Now") && t.shows("no sound"));
    t.mac.microphone = true;
    CHECK(t.stage.press("Enable Meetings") && t.mac.settings->meetings_enabled);
    CHECK(t.shows("Start recording") && !t.shows("Record") && t.watch.expired());
    t.stage.press("Settings");
    CHECK(!t.watch.expired() && t.shows("Record"));
}
TEST("record, stop, and read") {
    PageTest t([](PageTest &) {});
    CHECK(t.stage.press("Start recording") && t.mac.meetings.recording());
    t.now = t.mac.meetings.current()->created_at_ms + 59'000;
    CHECK(t.wait([&] { return !t.mac.meetings.list().empty(); }) && t.shows("Stop & transcribe") && t.shows("Listening for speech…"));
    CHECK(!t.shows("Rename") && !t.shows("Move to Trash"));

    // The page shows the next second and does not draw between the seconds.
    CHECK_EQ(t.stage.ui().next_frame().value_or(0ms).count(), 1000);
    CHECK(t.stage.ui().next_area().empty());
    t.now += 1300;
    t.w.refresh();
    CHECK_EQ(t.stage.ui().next_frame().value_or(0ms).count(), 700);
    CHECK(t.stage.ui().next_area().w > 0 && t.stage.ui().next_area().w < 60);

    t.mac.finish();
    CHECK(t.wait([&] { return t.shows("Move to Trash") && t.shows("Hello there"); }));
    CHECK(t.shows("Record") && !t.stage.ui().next_frame());
}
TEST("each state of a meeting has its texts") {
    const std::string before = "The first part is safe.", after = "This came after a pause.", problem = "The transcription model is unavailable.\nLoad a model.";
    for (const bool dark : { true, false }) {
        PageTest t([&](PageTest & p) {
            const MeetingLine lines[] = { line(MeetingTrack::system, 0, 4000, before), line(MeetingTrack::microphone, 100'000, 104'000, after) };
            Meeting           done = meeting("2026-12-28T16-27-50Z-1", "Design review", "Zoom", kNow - 1'800'000, 1'110'000);
            done.notes = MeetingNotes{ "", "We ship the capsule this week. Sasha measures the wave, and Alex reads the numbers again." };
            p.add(done, lines);
            // These two never got a finished transcript.
            Meeting failed = meeting("2026-12-28T15-27-50Z-1", "Planning", "Zoom", kNow - 5'400'000, 600'000);
            Meeting cut    = meeting("2026-12-28T14-27-50Z-1", "Standup", "Slack huddles", kNow - 9'000'000, 900'000);
            failed.status = MeetingStatus::failed, failed.error = problem, cut.status = MeetingStatus::recording;
            for (Meeting * m : { &failed, &cut }) m->folder = p.mac.meetings.library().root + "/" + m->id, CHECK(make_folders(m->folder) && save_manifest(*m));
            CHECK(write_file(cut.folder + "/transcript.rolling.ndjson", line_row(lines[0]) + "\n"));
        }, { .dark = dark });
        const auto show = [&](std::string_view name) { t.w.picture(std::format("page-{}-{}", name, dark ? "dark" : "light")); };
        CHECK(t.shows("Summary") && t.shows("Transcript") && t.shows(before) && t.shows(after));
        t.stage.pointer(t.stage.find(after)->rect.center());
        CHECK(t.shows("Delete"));
        show("summary");

        t.click("Planning");
        CHECK(t.wait([&] { return t.shows("No recoverable transcript is available."); }));
        CHECK(t.shows(problem) && t.shows("Recovered draft"));
        show("failed");

        t.click("Standup");
        CHECK(t.wait([&] { return t.shows(before); }));
        t.stage.pointer(t.stage.find(before)->rect.center());
        CHECK(t.shows("Recovered draft") && !t.shows("Delete") && t.shows("Move to Trash"));
        show("interrupted");

        t.mac.slow = true;
        CHECK(t.stage.press("Record"));
        CHECK(t.wait([&] { return t.mac.meetings.list().size() == 4; }));
        t.page->reveal(t.mac.meetings.current()->id);
        t.w.refresh();
        CHECK(t.shows("Live transcript") && t.shows("Listening for speech…"));
        t.now = t.mac.meetings.current()->created_at_ms + 61'000;
        t.w.refresh();
        show("live");
        t.mac.speak();
        CHECK(t.stage.press("Stop & transcribe"));
        CHECK(t.shows("Finalizing…") && t.shows("Draft transcript") && t.shows("Finishing transcript…") && !t.shows("Record") && !t.shows("Move to Trash"));
        show("transcribing");
        t.mac.slow = false;
        CHECK(t.wait([&] { return t.shows("Record") && t.shows("Transcript") && t.shows("Hello there"); }));
    }
}
TEST("a click, the arrows, and a search select a meeting") {
    PageTest          t;
    const std::string first = "Process Tap & Echo Envelope Review", second = "Blood Store Incremental Edit Sync";
    CHECK(t.selected(first) && t.shows("Alex") && t.shows("Yes, the real-time callback writes into the lock-free SPSC ring with zero allocations."));
    t.click(second);
    CHECK(t.selected(second) && !t.shows("Alex"));
    CHECK(t.wait([&] { return t.shows("Warm incremental checks finished in under one second across eight meeting modules."); }));
    t.stage.key(key::up);
    CHECK(t.selected(first) && t.wait([&] { return t.shows("Alex"); }));
    t.stage.key(key::up), t.stage.key(key::down), t.stage.key(key::down);
    CHECK(t.selected(second));

    // A letter goes into the search field without a click.
    t.stage.key(key::w, 0, "w");
    CHECK_EQ(t.stage.find("Search meetings")->value, "w");
    t.stage.type("warm");
    CHECK(t.wait([&] { return t.selected(second + " · Speaker") || t.selected(second + " · Them"); }));
    t.stage.type("zero allocations");
    CHECK(t.wait([&] { return t.selected(first + " · You") && t.shows("Alex"); }));
    t.stage.type("quasar");
    CHECK(t.wait([&] { return !t.shows("Alex") && !t.shows("Rename"); }));
    t.stage.key(key::escape);
    CHECK(t.shows(second) && t.selected(first) && t.stage.find("Search meetings")->value.empty() && !t.stage.ui().editing());
    t.stage.key(key::f, mod::left_cmd);
    CHECK(t.stage.ui().editing());
}

TEST("copy, the prompt for an agent, and the folder") {
    PageTest t;
    CHECK(t.stage.press("Copy Markdown") && clipboard::text().contains("# Process Tap & Echo Envelope Review") && clipboard::text().contains("lock-free SPSC ring"));
    CHECK(t.stage.press("Copy Agent Prompt") && clipboard::text() == agent_prompt(t.first()));
    CHECK(t.stage.press("Show in Finder") && t.files == std::vector{ t.first().export_path });
    CHECK(remove_file(t.first().export_path));
    CHECK(t.stage.press("Show in Finder") && t.files.back() == t.first().folder);

    t.click("Blood Store Incremental Edit Sync");
    t.stage.key(key::c, mod::left_cmd);
    CHECK(clipboard::text().contains("# Blood Store Incremental Edit Sync"));
}
TEST("rename a meeting") {
    PageTest          t;
    const std::string title = t.first().title;
    CHECK(t.stage.press("Rename") && t.stage.ui().editing() && t.stage.find("Meeting title")->value == title && !t.shows("Rename"));
    t.stage.key(key::down);  // The keys belong to the field.
    CHECK(t.selected(title));
    t.stage.type("Audio review");
    t.stage.key(key::escape);
    CHECK(!t.shows("Meeting title") && !t.stage.ui().editing() && t.first().title == title);

    CHECK(t.stage.press("Rename"));
    t.stage.type("Audio review");
    t.stage.key(key::enter);
    CHECK(t.wait([&] { return t.selected("Audio review") && t.shows("Rename"); }));
    CHECK(t.first().title == "Audio review" && !t.stage.ui().editing());

    // The other meeting does not get this title.
    CHECK(t.stage.press("Rename"));
    t.stage.type("Wrong");
    t.click("Blood Store Incremental Edit Sync");
    CHECK(!t.shows("Meeting title") && !t.stage.ui().editing());
}
TEST("name a speaker, and delete a turn") {
    PageTest t;
    t.click("Alex");
    CHECK(t.stage.ui().editing());
    t.stage.key(key::escape);
    CHECK(!t.stage.ui().editing() && t.shows("Alex"));

    t.click("Alex");
    t.stage.type("Sasha");
    t.stage.key(key::enter);
    CHECK(t.wait([&] { return t.shows("Sasha") && !t.shows("Alex"); }));
    CHECK_EQ(t.first().speakers.at(0).name, "Sasha");
    t.click("Sasha");
    t.stage.type("You");
    t.stage.key(key::enter);
    CHECK(t.wait([&] { return t.shows("invalid or reserved speaker name"); }));
    CHECK(t.shows("Sasha"));

    // The icon shows only under the pointer.
    const std::string words = "Nice. And how did the 20 millisecond dB echo envelope handle laptop speaker bleed?";
    t.stage.pointer({ 300, 400 });
    CHECK(!t.shows("Delete") && t.shows(words));
    t.stage.pointer(t.stage.find(words)->rect.center());
    CHECK(t.shows("Delete"));
    t.click("Delete");
    CHECK(t.wait([&] { return !t.shows(words); }));
    CHECK_EQ(t.mac.meetings.library().lines(t.first()).size(), 3u);
}
TEST("a meeting goes to the Trash after a question") {
    PageTest          t;
    const std::string title = t.first().title, file = t.first().export_path;
    CHECK(t.stage.press("Move to Trash") && t.shows("Trash recording & Markdown") && !t.shows("Rename"));
    CHECK(t.stage.press("Cancel") && t.shows("Rename") && !t.shows("Trash recording & Markdown"));
    t.stage.key(key::backspace, mod::left_cmd);
    CHECK(t.shows("Trash recording & Markdown"));
    t.stage.key(key::escape);
    CHECK(!t.shows("Trash recording & Markdown") && file_exists(file));
    t.stage.key(key::backspace, mod::left_cmd);
    CHECK(t.stage.press("Trash recording & Markdown") && !t.shows(title) && !file_exists(file));
    CHECK(t.selected("Blood Store Incremental Edit Sync") && t.mac.meetings.library().list().size() == 1);
    CHECK(t.wait([&] { return t.shows("Speaker") || !t.texts().empty(); }));
    t.stage.key(key::backspace, mod::left_cmd);
    CHECK(t.stage.press("Trash recording & Markdown") && t.shows("Start recording"));
}
TEST("a narrow window shows the list or the transcript") {
    PageTest          t(PageTest::demo, { .size = { 700, 560 } });
    const std::string first = t.first().title, second = "Blood Store Incremental Edit Sync", words = "Did the unmuted CoreAudio Process Tap stay glitch-free across route switches?";
    t.w.picture("page-narrow-list-dark");
    CHECK(t.selected(first) && !t.shows(words) && t.shows("Open"));
    t.click(second);
    CHECK(t.selected(second) && !t.shows("All"));
    t.stage.click(t.stage.find(second)->rect.center());
    CHECK(t.shows("All") && !t.shows(first) && !t.shows("Search meetings"));
    t.stage.press("All");
    CHECK(t.selected(second));
    t.stage.key(key::up), t.stage.key(key::enter);
    CHECK(t.wait([&] { return t.shows("All") && t.shows(words); }));
    t.w.picture("page-narrow-reader-dark");
    t.stage.key(key::escape);
    CHECK(t.selected(first) && !t.shows("All"));

    // The icons of a row, in the order of Hex 4.
    const auto left = [&](std::string_view label) { return t.stage.find(label)->rect.x; };
    CHECK(left("Move to Trash") < left("Show in Finder") && left("Show in Finder") < left("Copy Markdown") && left("Copy Markdown") < left("Open"));
    CHECK(t.stage.press("Copy Markdown") && clipboard::text().contains(first) && t.selected(first));
    CHECK(t.stage.press("Show in Finder") && t.files.size() == 1);
    CHECK(t.stage.press("Move to Trash") && t.shows("All") && t.shows("Trash recording & Markdown"));
    t.w.picture("page-narrow-confirm-dark");
    CHECK(t.stage.press("Trash recording & Markdown") && t.selected(second) && !t.shows(first));

    // A result of the search opens with one click.
    t.click("Search meetings");
    t.stage.type("incremental");
    CHECK(t.wait([&] { return t.shows(second + " · Speaker") || t.shows(second + " · Them"); }));
}
TEST("the settings for calls") {
    PageTest         t;
    const Settings & s = *t.mac.settings;
    t.missing          = { Permission::calendar };
    CHECK(t.stage.press("Settings") && !t.shows("Search meetings"));
    CHECK(t.stage.press("Automatic call detection") && !s.meetings_enabled && !t.mac.users);
    CHECK(t.stage.press("When a call starts: Off") && s.meetings_policy == MeetingPolicy::never_offer);
    CHECK(t.stage.press("Stop when call ends") && s.meetings_stop_on_end);
    CHECK(t.stage.press("Keep meetings: Forever") && s.meetings_retention == Retention::forever);
    CHECK(t.stage.press("Keep meetings: 24h") && s.meetings_retention == Retention::day);
    CHECK(t.stage.press("Allow") && t.asked == std::vector{ Permission::calendar });
    const Rect allow = t.stage.find("Allow")->rect;
    t.stage.click({ allow.x - 200, allow.center().y });  // The other parts of the row do the same.
    CHECK_EQ(t.asked.size(), 2u);
    CHECK(t.stage.press("Show recording indicator") && !s.meetings_indicator);
    t.stage.press("Remind me before meetings");
    CHECK(s.meetings_reminder);  // Without the calendar, the switch does nothing.
    t.missing = {};
    t.w.refresh();
    CHECK(!t.shows("Allow") && t.stage.press("Remind me before meetings") && !s.meetings_reminder);
    CHECK(t.stage.press("Descriptive Markdown filenames") && !s.meetings_descriptive_filenames);
    const Call slack = *call_of_app(kSlackKey), zoom = *call_of_app("us.zoom.xos");
    CHECK(t.stage.press("Don't offer") && policy_of(s, slack) == MeetingPolicy::ask);
    CHECK(t.stage.press("Ask each time") && policy_of(s, slack) == MeetingPolicy::always_record && policy_of(s, zoom) == MeetingPolicy::never_offer);

    CHECK(t.stage.press("Use speaker names in turns") && !s.meetings_speaker_names);
    t.stage.key(key::escape);
    CHECK(t.wait([&] { return t.shows("Search meetings") && !t.shows("Alex"); }));
}
TEST("a rule for each app and website") {
    PageTest         t(PageTest::demo, { .size = { 900, 1100 } });
    const Settings & s = *t.mac.settings;
    t.now              = t.mac.wall();
    t.mac.pages["com.brave.Browser"] = { "https://meet.google.com/abc-defg-hij", "" };
    t.mac.users.f({ *call_of_app("com.viber.osx") }), t.mac.wait(1s), t.mac.users.f({ *call_of_app("com.brave.Browser") }), t.mac.wait(1s), t.mac.users.f({});
    t.stage.press("Settings");
    t.stage.advance(1);
    t.w.picture("page-rules-dark");
    const auto buttons = [&] {
        std::string out;
        for (const AxNode & n : t.w.stage.ui().nodes())
            if (n.label == "Ask each time" || n.label == "Always record" || n.label == "Don't offer") out += n.label + '|';
        return out;
    };
    CHECK_EQ(buttons(), "Ask each time|Ask each time|Ask each time|Ask each time|Ask each time|");  // Google Meet, Viber, Slack, Zoom, and the other pages.
    CHECK(t.stage.press("Ask each time") && s.meetings_providers == std::vector<MeetingApp>{ { "meet.google.com", "Google Meet", MeetingPolicy::always_record } });
    CHECK(t.stage.press("Always record") && t.stage.press("Don't offer") && s.meetings_providers[0].policy == MeetingPolicy::ask);
}
TEST("the page tells which side gives no sound") {
    for (const bool dark : { true, false }) {
        PageTest   t(PageTest::demo, { .dark = dark });
        const auto show = [&](std::string_view name) { t.w.picture(std::format("page-{}-{}", name, dark ? "dark" : "light")); };
        CHECK(!t.shows("Open System Settings") && t.watch.expired());
        t.missing = { Permission::system_audio };
        t.w.refresh();
        show("no-permission");
        CHECK(t.stage.press("Open System Settings") && t.asked == std::vector{ Permission::system_audio } && !t.watch.expired());
        t.missing = {};
        t.w.refresh();
        CHECK(!t.shows("Open System Settings") && t.watch.expired());

        // Another app has the microphone.
        t.mac.users.f({ *call_of_app("us.zoom.xos") }), t.mac.wait(2s);
        CHECK(t.mac.press(Capsule::Action::record));
        t.now = t.mac.meetings.current()->created_at_ms + 16'000;
        t.mac.wait(16s);
        t.w.refresh();
        show("silent");
        CHECK(t.stage.press("Open System Settings") && t.asked.back() == Permission::microphone);
        t.mac.finish();
        CHECK(t.wait([&] { return !t.shows("Open System Settings"); }));
    }
    // A finished meeting tells it only if there are no words of the user.
    const std::string why = "Your microphone was silent for part of this call. Another app may have been using it with voice processing, so your side may be missing.";
    PageTest          t([](PageTest & p) {
        Meeting quiet = meeting("1", "Quiet", "Zoom", kNow - 60'000, 60'000), partly = meeting("2", "Partly", "Zoom", kNow - 120'000, 60'000);
        quiet.microphone.warning = partly.microphone.warning = "digital_silence";
        const MeetingLine lines[] = { line(MeetingTrack::system, 0, 900, "Can you hear me?"), line(MeetingTrack::microphone, 1000, 1900, "Yes.") };
        p.add(quiet, std::span(lines).first(1)), p.add(partly, lines);
    });
    CHECK(t.wait([&] { return t.shows(why); }));
    t.w.picture("page-silence-note-dark");
    t.click("Partly");
    CHECK(t.wait([&] { return t.shows("Yes."); }) && !t.shows(why));
}
TEST("a long name of a speaker leaves room for the time") {
    for (const float width : { 700.f, 1100.f }) {
        PageTest          t(PageTest::demo, { .size = { width, 560 } });
        const std::string name = "Maximiliane Wolfeschlegelsteinhausen of Acoustic Measurements 24";  // 64 characters, the limit.
        t.stage.key(key::enter);  // Opens the reader if there is no room for both.
        CHECK(t.wait([&] { return t.shows("Alex"); }));
        t.click("Alex");
        t.stage.type(name), t.stage.key(key::enter);
        CHECK(t.wait([&] { return t.shows(name); }));
        const Rect who = t.stage.find(name)->rect, words = t.stage.find("Did the unmuted CoreAudio Process Tap stay glitch-free across route switches?")->rect;
        CHECK(who.w > 100 && who.right() + 8.5f + 68 <= words.x + words.w / 0.93f);
        t.w.picture(std::format("page-long-name-{}-dark", width));
    }
}
TEST("other parts of the app open a meeting") {
    PageTest t;
    t.stage.press("Settings");
    CHECK(t.page->find("").size() == 2);
    t.page->find("blood store")[0].run();
    t.w.refresh();
    CHECK(t.selected("Blood Store Incremental Edit Sync"));
    t.page->reveal(t.first().id);
    t.w.refresh();
    CHECK(t.selected(t.first().title));
}
TEST("the quick find knows the meetings before the user opens the page") {
    struct Empty final : Pane {
        void draw(Ui &, Rect) override {}
    };
    PageTest   t;
    Meetings   unread(t.mac.settings, {});
    TestWindow w({ { Tab::general, [](TestWindow &) { return std::make_unique<Empty>(); } },
                   { Tab::meetings, [&](TestWindow &) { return std::make_unique<MeetingsPane>(t.mac.settings, unread, t.mac.calls, t.actions()); } } });
    const auto found = [&] {
        std::vector<std::string> out;
        for (const AxNode & n : w.stage.ui().nodes())
            if (n.role == "row" && n.value == "Meeting") out.push_back(n.label);
        return out;
    };
    w.stage.key(key::k, mod::left_cmd);
    w.stage.type("meeting");
    CHECK(unread.list().empty() && found() == std::vector<std::string>{ "Process Tap & Echo Envelope Review", "Blood Store Incremental Edit Sync" });
    w.stage.type("quasar");
    CHECK(found().empty());
    w.stage.type("blood store");
    CHECK(found() == std::vector<std::string>{ "Blood Store Incremental Edit Sync" });
    w.stage.key(key::enter);
    CHECK(w.view.tab() == Tab::meetings);
    CHECK(run_until([&] {
        w.refresh();
        const AxNode * row = w.stage.find("Blood Store Incremental Edit Sync");
        return row && row->value == "1";
    }));
}
TEST("a long transcript scrolls without a jump") {
    PageTest t([](PageTest & p) {
        std::vector<MeetingLine> lines;
        const std::string_view   words = "one two three four five six seven eight nine ten illumination milliseconds WWW iii ";
        for (int64_t at = 0; at < 3 * 3'600'000; at += 5000) {
            std::string text = std::format("Turn {}.", at);
            for (float n = uniform(0, 12); n > 1; --n) text += words.substr(0, static_cast<size_t>(uniform(20, 80)));
            lines.push_back(line(at % 10'000 ? MeetingTrack::microphone : MeetingTrack::system, at, at + 4000, text));
        }
        p.add(meeting("2026-12-28T10-00-00Z-1", "All hands", "Zoom", kNow - 6 * 3'600'000, 3 * 3'600'000), lines);
    });
    const auto turns = [&] {
        std::map<std::string, float> out;
        for (const AxNode & n : t.stage.ui().nodes())
            if (n.role == "text" && n.label.starts_with("Turn")) out[n.label] = n.rect.y;
        return out;
    };
    CHECK(turns().size() > 2 && turns().size() < 20);
    t.stage.pointer({ 700, 400 });
    const auto scroll = [&](float by) {
        const auto before = turns();
        t.stage.send({ .kind = Event::Kind::scroll, .at = { 700, 400 }, .scroll = { 0, by } });
        int same = 0;
        for (const auto & [text, y] : turns())
            if (const auto old = before.find(text); old != before.end() && y > 84.5f && old->second > 84.5f) ++same, CHECK(std::abs(y - old->second - by) < 0.51f);
        CHECK(same > 0);
    };
    for (int i = 0; i < 30; ++i) scroll(-150);
    for (int i = 0; i < 20; ++i) scroll(120);
    t.stage.key(key::end);
    t.stage.advance(2);
    CHECK(turns().contains(std::format("Turn {}", "10795000")) || std::ranges::any_of(turns(), [](const auto & e) { return e.first.starts_with("Turn 10795000"); }));
    for (int i = 0; i < 40; ++i) scroll(130);
}

}  // namespace cex
