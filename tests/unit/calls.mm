#include "calls/capsule_window.hpp"
#include "fake_calls.hpp"
#include "system/clipboard.hpp"

#import <AppKit/AppKit.h>
#import <objc/runtime.h>

namespace cex {
using Time   = CallDetector::Time;
using Action = CallDetector::Action;

// --- Apps and pages ------------------------------------------------------------------------------------------------

TEST("helper processes belong to their call app") {
    const auto key = [](std::string_view id) { return call_of_app(id).value_or(Call{}).key; };
    CHECK_EQ(key("us.zoom.xos"), "us.zoom.xos");
    CHECK_EQ(key("com.tinyspeck.slackmacgap.helper"), kSlackKey);
    CHECK_EQ(key("com.microsoft.teams.helper"), "com.microsoft.teams2");
    CHECK_EQ(key("com.apple.avconferenced"), "com.apple.FaceTime");
    CHECK_EQ(key("com.apple.WebKit.GPU"), "com.apple.Safari");
    for (const std::string_view other : { "", "com.apple.VoiceMemos", "anomaly.hex", "com.kitlangton.blood-hex.dev" }) CHECK(!call_of_app(other));

    const Call zoom = *call_of_app("us.zoom.xos"), brave = *call_of_app("com.brave.Browser.helper");
    CHECK(zoom.known && zoom.browser.empty() && zoom.can_always_record() && zoom.headline() == "Zoom call detected");
    CHECK(!brave.known && brave.browser == "com.brave.Browser" && !brave.can_always_record());
    CHECK_EQ(call_of_app(kSlackKey)->headline(), "Slack huddle detected");

    // The other names of an app belong to it too, in each case of the letters.
    for (const auto & [id, app] : { std::pair("us.zoom.CptHost", "us.zoom.xos"), { "com.logmein.GoToMeeting", "com.logmein.goto" }, { "com.gather.gather.helper", "com.gather.GatherV2" },
                                    { "app.tuple.sidekick", "app.tuple.app" }, { "io.aircall.phone", "io.aircall.workspace" }, { "com.tencent.tencentmeeting", "com.tencent.tencentmeeting" },
                                    { "com.tencent.meeting", "com.tencent.meeting" }, { "com.vng.zalo", "com.vng.zalo" }, { "org.telegram.desktop", "ru.keepcoder.Telegram" } })
        CHECK_EQ(key(id), app);
    // WebKit and Chromium run the sound of each new browser in a helper.
    for (const auto & [id, label] : { std::pair("company.thebrowser.dia.helper", "Dia"), { "net.imput.helium", "Helium" }, { "com.ardia.browser.helper", "Ardia" }, { "at.studio.AsideBrowser", "Aside" },
                                      { "company.thebrowser.Browser", "Arc" }, { "app.zen-browser.plugincontainer", "Zen" } }) {
        const auto call = call_of_app(id);
        CHECK(call && call->label == label && !call->known && call->browser == call->key);
    }
    CHECK(call_of_app("com.viber.osx")->notes && call_of_app("com.tencent.xinWeChat")->notes && !zoom.notes && !call_of_app("com.ringcentral.glip")->notes);
}
TEST("the address of a page tells the call service") {
    const Call brave = *call_of_app("com.brave.Browser");
    const auto page  = [&](std::string url) { return call_on_page(brave, { std::move(url), "" }); };
    const auto is    = [&](const std::string & url, std::string_view key, std::string_view label) {
        const Call c = page(url);
        return CHECK_EQ(c.key, key) && CHECK_EQ(c.label, label) && CHECK(c.known && c.browser == brave.browser && c.can_always_record());
    };
    is("https://meet.google.com/abc-defg-hij", "meet.google.com", "Google Meet");
    is("https://teams.microsoft.com/v2/", "com.microsoft.teams2", "Microsoft Teams");
    is("https://us02web.zoom.us/j/123456", "us.zoom.xos", "Zoom");
    is("https://acme.webex.com/meet/room", "com.webex.meetingmanager", "Webex");
    is("https://team.daily.co/room", "daily.co", "Daily");
    is("https://user:secret@WWW.Discord.COM.:443/channels?x=1", "com.hnc.Discord", "Discord");
    is("https://acme.zoomgov.com/wc/123/join", "us.zoom.xos", "Zoom");
    is("https://app.cal.com/video/abc", "cal.com", "Cal Video");
    is("https://mail.google.com/chat/u/0/#chat/space/1", "chat.google.com", "Google Chat");
    is("https://m.facebook.com/messages/t/1", "messenger.com", "Messenger");
    is("https://meet.goto.com/123456789", "com.logmein.goto", "GoTo");
    is("https://8x8.vc/acme/room", "com.electron.8x8---virtual-office", "8x8 Work");
    is("https://acme.larksuite.com/j/123", "com.larksuite.larkApp", "Lark");
    is("https://clinic.doxy.me/doctor", "doxy.me", "Doxy.me");
    is("https://acme.app.gong.io/call", "gong.io", "Gong");
    is("https://bbb.school.example/html5client/join?sessionToken=x", "bbb.school.example", "BigBlueButton");

    // Other pages keep their host, and they need more time for an offer.
    const auto other = [&](const std::string & url, std::string_view host) {
        const Call c = page(url);
        return CHECK_EQ(c.key, host) && CHECK(c.label == host && !c.known && c.can_always_record());
    };
    other("http://blood-assemble.localhost:1355/take", "blood-assemble.localhost");
    other("https://WWW.Example.COM./board?x=1", "example.com");
    other("https://zoom.us/pricing", "zoom.us");
    other("https://notzoom.us/j/1", "notzoom.us");
    other("https://meet.google.com/landing", "meet.google.com");
    other("https://daily.co/blog", "daily.co");
    other("https://docs.daily.co/reference", "docs.daily.co");
    other("https://doxy.me/pricing", "doxy.me");
    other("https://app.coderpad.io/login", "app.coderpad.io");
    other("https://facebook.com/marketplace", "facebook.com");
    other("https://app.gong.io/x", "app.gong.io");
    other("https://meet.livekit.io/", "meet.livekit.io");

    for (const char * bad : { "", "brave://settings", "https://", "https://[::1]/x", "https://a b/", "file:///etc/passwd" }) CHECK(page(bad) == brave);
}
TEST("the tab of Google Meet tells the name of the meeting") {
    const Call brave = *call_of_app("com.brave.Browser");
    const auto name  = [&](std::string title, std::string url = "https://meet.google.com/abc-defg-hij") { return call_on_page(brave, { std::move(url), std::move(title) }).title; };
    CHECK_EQ(name("Meet - Design sync - Audio playing - Brave"), "Design sync");
    CHECK_EQ(name("Meet – Planung – Brave"), "Planung – Brave");
    CHECK_EQ(name("Meet - Design sync - Google Meet", ""), "Design sync");
    CHECK(name("Meet - abc-defg-hij - Brave").empty() && name("Meet - Google Meet - Brave").empty() && name("Project notes - Brave").empty());
    CHECK(name("Meet - Design sync - Brave", "https://docs.google.com/document/d/1").empty());
    CHECK_EQ(call_on_page(brave, { "", "Meet - abc-defg-hij" }).key, "meet.google.com");
}
TEST("the page with the call wins over the first page") {
    const Page p = call_page(std::vector<std::string>{ "https://docs.google.com/doc", "https://meet.google.com/abc-defg-hij" }, std::vector<std::string>{ "Docs", "Meet - Design sync - Brave" });
    CHECK(p.url == "https://meet.google.com/abc-defg-hij" && p.title == "Meet - Design sync - Brave");
    const Page first = call_page(std::vector<std::string>{ "https://a.example", "https://b.example" }, {});
    CHECK(first.url == "https://a.example" && first.title.empty());
}
TEST("rules for one app") {
    Settings   s;
    const auto rule = [&](std::string_view key) { return policy_of(s, { .key = std::string(key) }); };
    CHECK(rule("us.zoom.xos") == MeetingPolicy::ask);
    set_policy(s, "us.zoom.xos", "Zoom", MeetingPolicy::always_record);
    set_policy(s, "teams.live.com", "Teams", MeetingPolicy::never_offer);
    CHECK(rule("us.zoom.xos") == MeetingPolicy::always_record && rule("com.microsoft.teams2") == MeetingPolicy::never_offer);
    // Older versions had several entries for Microsoft Teams.
    s.meetings_providers.push_back({ "teams.microsoft.com", "Teams", MeetingPolicy::ask });
    set_policy(s, "com.microsoft.teams2", "Microsoft Teams", MeetingPolicy::ask);
    CHECK(s.meetings_providers.size() == 2 && s.meetings_providers[1] == MeetingApp{ "com.microsoft.teams2", "Microsoft Teams", MeetingPolicy::ask });
    // The rules that had the old default follow the new default.
    set_default_policy(s, MeetingPolicy::never_offer);
    CHECK(rule("com.microsoft.teams2") == MeetingPolicy::never_offer && rule("us.zoom.xos") == MeetingPolicy::always_record && rule("other") == MeetingPolicy::never_offer);
}
TEST("the rule for browsers is for each page without its own rule") {
    const Call brave = *call_of_app("com.brave.Browser"), arc = *call_of_app("company.thebrowser.Browser"), zoom = *call_of_app("us.zoom.xos");
    const Call meet = call_on_page(arc, { "https://meet.google.com/abc-defg-hij", "" }), board = call_on_page(arc, { "https://board.example/x", "" });
    Settings   s;
    // Hex 4 and older versions of Cex saved it with the key of Brave, so it did nothing in the other browsers.
    s.meetings_providers = { { "com.brave.Browser", "Browser calls", MeetingPolicy::never_offer } };
    CHECK(policy_of(s, brave) == MeetingPolicy::never_offer && policy_of(s, meet) == MeetingPolicy::never_offer && policy_of(s, zoom) == MeetingPolicy::ask);
    set_policy(s, "meet.google.com", "Google Meet", MeetingPolicy::ask);
    CHECK(policy_of(s, meet) == MeetingPolicy::ask && policy_of(s, board) == MeetingPolicy::never_offer);
    set_policy(s, std::string(kBrowserCalls), std::string(kBrowserCalls), MeetingPolicy::always_record);
    CHECK(s.meetings_providers.size() == 2 && s.meetings_providers[0].key == kBrowserCalls);
    // Only a call service starts a recording without a question.
    CHECK(policy_of(s, call_on_page(brave, { "https://whereby.com/room", "" })) == MeetingPolicy::always_record && policy_of(s, board) == MeetingPolicy::ask && policy_of(s, brave) == MeetingPolicy::ask);
    // The capsule saves a rule for a Brave window without a page. It is not the rule for all browsers.
    s.meetings_providers = { { "com.brave.Browser", "Brave", MeetingPolicy::never_offer } };
    CHECK(policy_of(s, brave) == MeetingPolicy::never_offer && policy_of(s, meet) == MeetingPolicy::ask);
}
TEST("each app and website with a call gets a rule") {
    const TempFolder  dir;
    const std::string path = dir / "seen-calls.json";
    const Call        zoom = *call_of_app("us.zoom.xos"), brave = *call_of_app("com.brave.Browser");
    const Call        meet = call_on_page(brave, { "https://meet.google.com/abc-defg-hij", "" }), board = call_on_page(brave, { "https://board.example/x", "" });
    constexpr int64_t minute = 60'000, start = 1'700'000'000'000;
    // Hex 3 wrote this file.
    CHECK(write_file(path, R"([{"key":"com.hnc.Discord","label":"Discord","application":"com.hnc.Discord","last_seen_ms":5},{"key":"doxy.me","label":"Doxy.me","last_seen_ms":9}])"));
    SeenCalls  seen(path);
    const auto keys = [&] {
        std::string out;
        for (const SeenCall & c : SeenCalls(path).list()) out += c.label + ' ';
        return out;
    };
    CHECK(seen.list().size() == 2 && seen.list()[0].key == "doxy.me");
    seen.note(meet, start), seen.note(board, start + minute), seen.note(meet, start + 2 * minute);
    CHECK_EQ(keys(), "board.example Google Meet Doxy.me Discord ");  // A second call in the same hour changes nothing.
    seen.note(meet, start + 61 * minute);
    CHECK_EQ(keys(), "Google Meet board.example Doxy.me Discord ");

    Settings s;
    set_policy(s, "meet.google.com", "Google Meet", MeetingPolicy::always_record);
    set_policy(s, "com.viber.osx", "Viber", MeetingPolicy::never_offer);
    s.meetings_providers.push_back({ "com.brave.Browser", "Browser calls", MeetingPolicy::never_offer });
    seen.note(brave, start + 62 * minute);
    std::string rows;
    for (const CallRule & r : call_rules(s, seen.list())) rows += std::format("{} {}{}{}\n", r.label, name_of(r.policy), r.seen_ms ? " seen" : "", r.always ? "" : " asks");
    CHECK_EQ(rows, "Brave never_offer seen asks\nGoogle Meet always_record seen\nboard.example never_offer seen\nDoxy.me never_offer seen\nDiscord ask seen\n"
                   "Slack huddles ask\nZoom ask\nViber never_offer\nBrowser calls never_offer\n");
    for (int i = 0; i < 80; ++i) seen.note({ .key = std::format("host{}.example", i), .label = "x" }, start + i);
    CHECK(seen.list().size() == 64 && seen.list()[0].key == "host79.example");
    CHECK(SeenCalls(dir / "nothing.json").list().empty() && call_rules({}, {}).size() == 3);
}

// --- Detector ------------------------------------------------------------------------------------------------------

// Runs the detector like the app does: an update after each change, and one at each deadline.
struct Sim {
    CallDetector      detector;
    Settings          settings = [] { Settings s; return s.meetings_enabled = true, s; }();
    std::vector<Call> now_active;
    Time              now = Time() + 1000s;
    bool              recording = false;
    int               updates = 0;
    std::vector<Action> actions;

    void update() {
        ++updates;
        if (const Action a = detector.update(now_active, settings, recording, now); a != Action::none) actions.push_back(a);
    }
    void active(std::vector<Call> calls) { now_active = std::move(calls), update(); }
    void run(Clock::duration time) {
        const Time end = now + time;
        while (detector.deadline() && *detector.deadline() <= end) {
            CHECK(*detector.deadline() >= now);
            now = *detector.deadline();
            const int before = updates;
            update();
            if (!CHECK(!detector.deadline() || *detector.deadline() > now || updates == before)) return;
        }
        now = end;
    }
    void sleep(Clock::duration time) { now += time, update(); }
    void start(std::optional<Call> call) { detector.started(call), recording = true, update(); }
    void stop() { detector.stopped(now), recording = false, update(); }
};
static const Call kZoom = *call_of_app("us.zoom.xos"), kSlack = *call_of_app(kSlackKey), kBrave = *call_of_app("com.brave.Browser");
static const Call kMeet = call_on_page(kBrave, { "https://meet.google.com/abc-defg-hij", "" }), kBoard = call_on_page(kBrave, { "https://board.example/x", "" });

TEST("a call needs two seconds, and an unknown page needs twenty") {
    for (const auto & [call, needed] : { std::pair(kZoom, 2s), std::pair(kMeet, 2s), std::pair(kSlack, 20s), std::pair(kBrave, 20s), std::pair(kBoard, 20s) }) {
        Sim c;
        c.active({ call });
        c.run(needed - 1ms);
        CHECK(!c.detector.offer());
        c.run(1ms);
        CHECK(c.detector.offer() && *c.detector.offer() == call && c.actions.empty());
    }
}
TEST("without a call, the detector needs no timer") {
    Sim c;
    c.active({});
    CHECK(!c.detector.deadline());
    c.active({ kZoom });
    c.run(1s);
    c.active({});
    CHECK(!c.detector.deadline());
    c.settings.meetings_enabled = false;
    c.active({ kZoom });
    c.run(1h);
    CHECK(!c.detector.deadline() && !c.detector.offer());
}
TEST("a call app can lose the microphone for two seconds") {
    Sim c;
    c.active({ kSlack });
    c.run(10s);
    c.active({});
    c.run(1900ms);
    c.active({ kSlack });
    c.run(8100ms);
    CHECK(c.detector.offer());  // 20 seconds from the start.
    c.active({});
    c.run(1900ms);
    c.active({ kSlack });
    c.run(10s);
    CHECK(c.detector.offer());
    c.active({});
    c.run(2s);
    CHECK(!c.detector.offer() && !c.detector.deadline());
    // It left before the user answered, so the next call gets an offer.
    c.active({ kSlack });
    c.run(20s);
    CHECK(c.detector.offer());

    Sim longer;
    longer.active({ kSlack });
    longer.run(10s);
    longer.active({});
    longer.run(3s);
    longer.active({ kSlack });
    longer.run(19s);
    CHECK(!longer.detector.offer());
    longer.run(1s);
    CHECK(longer.detector.offer());
}
TEST("sleep starts the time again") {
    Sim c;
    c.active({ kSlack });
    c.run(5s);
    c.sleep(1h);
    CHECK(!c.detector.offer());
    c.run(19s);
    CHECK(!c.detector.offer());
    c.run(1s);
    CHECK(c.detector.offer());
}
TEST("a dismissed call gets no new offer until it is away for a minute") {
    Sim c;
    c.active({ kSlack });
    c.run(20s);
    c.detector.dismiss_offer();
    c.update();
    c.run(10min);
    CHECK(!c.detector.offer());
    c.active({ kSlack, kBrave });  // Another app does not end the silence.
    c.active({ kSlack });
    c.run(1min);
    CHECK(!c.detector.offer());
    c.active({});
    c.run(59s);
    c.active({ kSlack });
    c.run(1min);
    CHECK(!c.detector.offer());
    c.active({});
    c.run(60s);
    c.active({ kSlack });
    c.run(20s);
    CHECK(c.detector.offer());
}
TEST("an offer without an answer ends after twenty seconds") {
    Sim c;
    c.active({ kZoom });
    c.run(2s + 19999ms);
    CHECK(c.detector.offer());
    c.run(1ms);
    CHECK(!c.detector.offer());
    c.run(1h);
    CHECK(!c.detector.offer());
    // Another call at the same time gets its own offer.
    c.active({ kZoom, kMeet });
    c.run(2s);
    CHECK(c.detector.offer() && c.detector.offer()->key == kMeet.key);
}
TEST("the time of an offer stops while the user reads the rules") {
    Sim c;
    c.active({ kZoom });
    c.run(12s);
    c.detector.hold_offer(true, c.now);
    c.run(5min);
    CHECK(c.detector.offer() && !c.detector.deadline());
    c.detector.hold_offer(false, c.now);
    c.update();
    c.run(19s);
    CHECK(c.detector.offer());
    c.run(1s);
    CHECK(!c.detector.offer());
    // The time that is left stays.
    Sim d;
    d.active({ kZoom });
    d.run(4s);
    d.detector.hold_offer(true, d.now);
    d.run(1s);
    d.detector.hold_offer(false, d.now);
    d.run(16s);
    CHECK(d.detector.offer());
    d.run(1s);
    CHECK(!d.detector.offer());
}
TEST("rules decide between a question, a recording, and nothing") {
    Sim c;
    set_policy(c.settings, kZoom.key, "Zoom", MeetingPolicy::always_record);
    set_policy(c.settings, kMeet.key, "Google Meet", MeetingPolicy::never_offer);
    c.active({ kMeet });
    c.run(1h);
    CHECK(!c.detector.offer() && c.actions.empty() && !c.detector.deadline());
    c.active({ kMeet, kZoom });
    c.run(2s);
    CHECK(c.actions == std::vector{ Action::record } && c.detector.candidate() == kZoom);
    c.run(2s);  // The recorder was busy.
    CHECK_EQ(c.actions.size(), 2u);
    c.start(c.detector.candidate());
    c.run(1h);
    CHECK(c.actions.size() == 2 && !c.detector.deadline());
}
TEST("a new title of the page comes to the offer") {
    Sim c;
    c.active({ kMeet });
    c.run(3s);
    Call named  = kMeet;
    named.title = "Design sync";
    c.active({ named });
    CHECK(c.detector.offer() && c.detector.offer()->title == "Design sync");
}
TEST("the end of a call, and the time to keep the recording") {
    Sim c;
    c.settings.meetings_stop_on_end = true;
    c.active({ kSlack });
    c.start(kSlack);
    c.run(100s);
    CHECK(!c.detector.deadline());
    c.active({});
    c.run(2999ms);
    CHECK(!c.detector.ended());
    c.run(1ms);
    CHECK(c.detector.ended() && c.detector.ended()->label == "Slack huddles" && c.detector.ended()->stop_at == c.now + 30s);
    c.active({ kSlack });  // The call comes back.
    CHECK(!c.detector.ended() && !c.detector.deadline());
    c.active({});
    c.run(33s);
    CHECK(c.actions == std::vector{ Action::stop });
    c.stop();
    CHECK(!c.detector.ended() && !c.detector.deadline());

    // The user wants to record until the end, or the setting is off.
    Sim keep;
    keep.settings.meetings_stop_on_end = true;
    keep.active({ kZoom });
    keep.start(kZoom);
    keep.active({});
    keep.run(5s);
    keep.detector.keep_recording();
    keep.update();
    keep.run(1h);
    CHECK(keep.actions.empty() && !keep.detector.ended());
    keep.active({ kZoom });
    keep.active({});
    keep.settings.meetings_stop_on_end = false;
    keep.run(3s);
    CHECK(keep.detector.ended() && !keep.detector.ended()->stop_at && !keep.detector.deadline());
}
TEST("the end of a call waits after sleep") {
    Sim c;
    c.active({ kZoom });
    c.start(kZoom);
    c.active({});
    c.sleep(1h);
    CHECK(!c.detector.ended());
    c.run(3s);
    CHECK(c.detector.ended());
}
TEST("the setting changes during the countdown") {
    Sim c;
    c.settings.meetings_stop_on_end = true;
    c.active({ kZoom });
    c.start(kZoom);
    c.active({});
    c.run(5s);
    CHECK(c.detector.ended() && c.detector.ended()->stop_at);
    c.settings.meetings_stop_on_end = false;
    c.update();
    CHECK(c.detector.ended() && !c.detector.ended()->stop_at);
}
TEST("a browser shows another page during its call") {
    Sim c;
    c.active({ kMeet });
    c.start(kMeet);
    c.active({ kBoard });
    c.run(1min);
    CHECK(!c.detector.ended());
    c.active({ kBrave });
    c.run(1min);
    CHECK(!c.detector.ended());
    c.active({ kZoom });
    c.run(3s);
    CHECK(c.detector.ended());
}
TEST("a recording without a call does not end by itself") {
    Sim c;
    c.active({ kZoom });
    c.run(2s);
    c.start({});  // The user starts it from the menu, and the offer goes away.
    CHECK(!c.detector.offer() && !c.detector.deadline());
    c.active({});
    c.run(1h);
    CHECK(c.actions.empty() && !c.detector.ended());
    c.stop();
    c.active({ kZoom });
    c.run(1h);
    CHECK(!c.detector.offer());
}
TEST("after a recording, the same call gets no offer") {
    Sim c;
    c.active({ kZoom });
    c.start(kZoom);
    c.stop();
    c.run(1h);
    CHECK(!c.detector.offer());
    c.active({});
    c.run(1min);
    c.active({ kZoom });
    c.run(2s);
    CHECK(c.detector.offer());

    Sim never;  // The call ended before the recording began.
    never.start(kZoom);
    never.stop();
    never.run(1min);
    never.active({ kZoom });
    never.run(2s);
    CHECK(never.detector.offer());
}
TEST("random calls keep the rules of the detector") {
    const std::vector<Call> all{ kZoom, kSlack, kMeet, kBrave, kBoard };
    for (int round = 0; round < 200; ++round) {
        Sim c;
        c.settings.meetings_stop_on_end = round % 2;
        if (round % 3 == 0) set_policy(c.settings, kZoom.key, "Zoom", MeetingPolicy::always_record);
        for (int step = 0; step < 60; ++step) {
            std::vector<Call> some;
            for (const Call & call : all)
                if (rng()() % 4 == 0) some.push_back(call);
            c.active(some);
            c.run(std::chrono::milliseconds(rng()() % 30'000));
            if (rng()() % 8 == 0) c.recording ? c.stop() : c.start(rng()() % 2 ? std::optional(all[rng()() % all.size()]) : std::nullopt);
            if (rng()() % 8 == 0) c.detector.dismiss_offer(), c.update();
            if (rng()() % 8 == 0) c.detector.hold_offer(rng()() % 2, c.now), c.update();
            if (rng()() % 8 == 0) c.detector.keep_recording(), c.update();
            if (rng()() % 20 == 0) c.sleep(1h);
            CHECK(!c.recording || !c.detector.offer());
            CHECK(c.recording || !c.detector.ended());
            CHECK(!c.detector.deadline() || *c.detector.deadline() >= c.now);
            if (c.detector.offer()) CHECK(policy_of(c.settings, *c.detector.offer()) == MeetingPolicy::ask);
        }
    }
}

// --- Calendar ------------------------------------------------------------------------------------------------------

static CalendarEvent event(std::string id, int64_t start, int64_t end) { return { .id = id, .title = "Event " + id, .start_ms = start, .end_ms = end }; }

TEST("the event of a recording is the one that runs now, or the nearest one") {
    const int64_t now = 1'000'000;
    const auto    at  = [&](std::vector<CalendarEvent> events) {
        const auto * e = event_at(events, now);
        return e ? e->id : "";
    };
    CHECK_EQ(at({ event("soon", 1'120'000, 1'200'000), event("now", 940'000, 1'060'000) }), "now");
    CHECK_EQ(at({ event("edge", now + 300'000, now + 360'000) }), "edge");
    CHECK_EQ(at({ event("late", now + 300'001, now + 360'000) }), "");
    CHECK_EQ(at({ event("far", now - 200'000, now + 1000), event("near", now - 1000, now + 1000) }), "near");
    std::vector<CalendarEvent> no(5, event("no", now - 1000, now + 1000));
    no[0].all_day = no[1].free = no[2].cancelled = no[3].declined = true;
    no[4].title                                                   = "  ";
    CHECK_EQ(at(no), "");
}
TEST("reminders come five minutes before an event and stay for five minutes") {
    const int64_t                    minute = 60'000, start = 100 * minute;
    const std::vector<CalendarEvent> one{ event("a", start, start + 30 * minute) };
    CHECK(!event_to_announce(one, start - 5 * minute - 1) && event_to_announce(one, start - 5 * minute));
    CHECK(event_to_announce(one, start + 5 * minute) && !event_to_announce(one, start + 5 * minute + 1));
    CHECK(!event_to_announce(one, start, std::vector<std::string>{ "a" }));
    const std::vector<CalendarEvent> two{ event("a", start + 2 * minute, start + 9 * minute), event("b", start + minute, start + 9 * minute), event("old", start - 9 * minute, start - minute) };
    CHECK_EQ(event_to_announce(two, start)->id, "b");
    CHECK_EQ(event_to_announce(two, start, std::vector<std::string>{ "b" })->id, "a");

    // One look at each announced time sees every change.
    const auto state = [&](int64_t t) {
        const auto * e = event_to_announce(two, t);
        return e ? e->id + start_label(e->start_ms, t) : std::string();
    };
    int looks = 0;
    std::string seen = state(0);
    int64_t     next = next_announcement(two, 0);
    for (int64_t t = 0; t < start + 60 * minute; t += 500) {
        while (next <= t) {
            seen           = state(next);
            const int64_t after = next_announcement(two, next);
            if (!CHECK(after > next)) return;
            next = after, ++looks;
        }
        if (!CHECK_EQ(seen, state(t))) break;
    }
    CHECK(looks <= 24 && next == INT64_MAX);
}
TEST("the menu shows the next events") {
    const int64_t              now = 1'000'000, hour = 3'600'000;
    std::vector<CalendarEvent> all{ event("late", now + 3 * hour, now + 4 * hour), event("soon", now + hour, now + 2 * hour), event("free", now + 2 * hour, now + 3 * hour),
                                    event("past", now - 500'000, now - 100'000),   event("far", now + 13 * hour, now + 14 * hour), event("no", now, now + 1000),
                                    event("no", now, now + 1000),                  event("no", now, now + 1000) };
    all[2].free = true;  // The user still wants to see it.
    all[5].all_day = all[6].cancelled = all[7].declined = true;
    const auto ids = [](const std::vector<CalendarEvent> & events) {
        std::string out;
        for (const auto & e : events) out += e.id + " ";
        return out;
    };
    CHECK_EQ(ids(upcoming_events(all, now)), "soon free late ");
    CHECK_EQ(ids(upcoming_events(all, now, 2)), "soon free ");
    CHECK(start_label(1000, 1000) == "now" && start_label(999, 1000) == "now" && start_label(1000 + 59'999, 1000) == "in <1m" && start_label(1000 + 60'000, 1000) == "in 1m");
    CHECK(start_label(5 * 60'000, 0) == "in 5m" && start_label(hour, 0) == "in 1h" && start_label(90 * 60'000, 0) == "in 1h 30m");
}
TEST("an invitation opens only a known call service") {
    CHECK_EQ(call_link("  HTTPS://Acme.Zoom.us/j/123?pwd=x  "), "HTTPS://Acme.Zoom.us/j/123?pwd=x");
    CHECK_EQ(call_link("Agenda: https://docs.google.com/d/1. Join (https://meet.google.com/abc-defg-hij), Room 4"), "https://meet.google.com/abc-defg-hij");
    CHECK_EQ(call_link("<a href=\"https://teams.microsoft.com/l/meetup-join/19%3ameeting/0?context=1\">Join</a>"), "https://teams.microsoft.com/l/meetup-join/19%3ameeting/0?context=1");
    CHECK_EQ(call_link("http_link:http://acme.webex.com/meet/room!"), "http://acme.webex.com/meet/room");
    CHECK_EQ(call_link("Webinar https://us02web.zoom.us/w/9 or https://whereby.com/room"), "https://us02web.zoom.us/w/9");
    for (const char * bad : { "", "http", "https://", "Room 4", "https://example.com/zoom.us/j/1", "javascript:alert(1)", "file:///zoom.us/j/1", "ftp://zoom.us/j/1", "https://zoom.us/pricing", "https://notzoom.us/j/1",
                              "https://zoom.us.evil.example/j/1", "https://zoom.us@evil.example/j/1", "https://evil.example\\@zoom.us/j/1", "https://evil.example/\\@zoom.us/j/1", "https://evil.example?x=@zoom.us/j/1",
                              "https://evil.example#@zoom.us/j/1", "https://meet.google.com/new" })
        CHECK_EQ(call_link(bad), "");
}

// --- Slack huddles -------------------------------------------------------------------------------------------------

TEST("the tiles of a huddle tell who speaks") {
    using Tiles     = std::vector<HuddleTile>;
    const auto tile = [](std::string id, bool speaking, std::string title = "", std::vector<std::string> names = {}) {
        return HuddleTile{ .speaking = speaking, .dom_id = std::move(id), .names = std::move(names), .title = std::move(title) };
    };
    const std::string own = "huddle-grid-gridcell-self_U1", mira = "huddle-grid-gridcell-c1_U2", sam = "huddle-grid-gridcell-c3_U3";

    // The user and one other person speak: the other person has the floor. A second tile of a person changes nothing.
    Tiles all{ tile(own, true, "View Kit's profile"), tile(mira, true, "View Wrong's profile", { "***", "Mira Okonkwo" }),
               tile("huddle-grid-gridcell-c2_U2", false, "", { "Ignored" }), tile(sam, false) };
    all[3].description = "View Sam’s profile";
    const auto shows = [](const CallLook & look, std::string_view people, std::string_view speaker) {
        std::string all;
        for (const auto & [id, name, self] : look.people) all += std::format("{}={}{} ", id, name, self ? "*" : "");
        CHECK(look.certain);
        CHECK_EQ(trim(all), people);
        CHECK_EQ(look.speaker, speaker);
    };
    shows(read_tiles(all), "U1=Kit* U2=Mira Okonkwo U3=Sam", "U2");
    shows(read_tiles(Tiles{ tile(mira, true), tile(sam, true) }), "U2= U3=", "");
    shows(read_tiles(Tiles{ tile(own, true), tile(mira, false) }), "U1=* U2=", "U1");
    shows(read_tiles(Tiles{ tile("", true), tile(mira, true) }), "U2=", "");  // Somebody without an id speaks too.
    shows(read_tiles(Tiles{ tile("huddle-grid-gridcell-c9_U1", true), tile(own, false, "View Kit's profile"), tile(mira, true) }), "U1=Kit* U2=", "U2");
    shows(read_tiles(Tiles{ tile("custom", true, "Mute Mira") }), "custom=", "custom");
    shows(read_tiles(Tiles{ tile("huddle-grid-gridcell-conn_", true) }), "huddle-grid-gridcell-conn_=", "huddle-grid-gridcell-conn_");
    shows(read_tiles({}), "", "");

    Tiles two{ tile(mira, false), tile(sam, false) };
    two[1].window = 1;
    CHECK(!read_tiles(two).certain);
}

// --- The capsule --------------------------------------------------------------------------------------------------

// The capsule in a stage, with a clock of its own.
struct CapsuleStage {
    using Act = Capsule::Action;
    Capsule::Time    now = Clock::now();
    std::vector<Act> actions;
    Capsule          capsule{ [this](Act a) { return actions.push_back(a), true; }, [this] { return now; } };
    ui::Stage        stage{ [this](ui::Ui & ui) { capsule.draw(ui); }, { 640, 320 }, ui::make_theme(true), 1 };

    explicit CapsuleStage(Capsule::Content content, Corner corner = Corner::top_left) {
        capsule.corner = corner;
        show(std::move(content));
    }
    void show(Capsule::Content content) {
        capsule.show(std::move(content));
        run(1);
    }
    void run(double seconds) {
        for (; seconds > 0; seconds -= 1.0 / 60) {
            now += std::chrono::microseconds(16'667);
            stage.advance(1.0 / 60);
        }
    }
    void point(ui::Point p) {
        stage.pointer(p);
        run(1);
    }
    [[nodiscard]] ui::Rect pill() const { return capsule.pill(); }
    bool                   took(Act a) { return std::exchange(actions, {}) == std::vector{ a }; }
    [[nodiscard]] auto     wait() { return stage.ui().next_frame(); }
};

TEST("each state of the capsule has its size and its buttons in all corners") {
    using C = Capsule;
    const auto soon = Clock::now() + 23s, start = Clock::now() - std::chrono::seconds(267), early = Clock::now() - std::chrono::seconds(3661);
    struct Case {
        C::Content       content;
        ui::Size         size;
        std::string_view buttons;
        bool             open = false;
    };
    for (const auto & [content, size, buttons, open] : std::vector<Case>{
             { C::Recording{ start }, { 112, 36 }, "" },
             { C::Recording{ early }, { 132, 36 }, "" },
             { C::Recording{ .since = start, .muted = true }, { 132, 36 }, "" },
             { C::Recording{ .since = start, .paused = true, .muted = true }, { 114, 36 }, "" },
             { C::Recording{ .since = start, .warning = "Microphone is silent" }, { 246, 36 }, "" },
             { C::Recording{ .since = early, .warning = "Microphone is silent" }, { 266, 36 }, "" },
             { C::Recording{ .since = early, .warning = "Can’t hear the call" }, { 254, 36 }, "" },
             { C::Recording{ .since = start, .muted = true, .warning = "Microphone is silent" }, { 132, 36 }, "" },
             { C::Recording{ .since = start, .paused = true, .warning = "Microphone is silent" }, { 114, 36 }, "" },
             { C::Recording{ .since = start, .title = "Design sync", .warning = "Microphone is silent" }, { 272, 193 }, "Mute, Pause, Stop, Copy agent prompt, Copy transcript, Open in Cex", true },
             { C::Recording{ start, "Design sync" }, { 272, 193 }, "Mute, Pause, Stop, Copy agent prompt, Copy transcript, Open in Cex", true },
             { C::Recording{ start, "A title that needs much more space", true, true }, { 272, 193 }, "Unmute, Resume, Stop, Copy agent prompt, Copy transcript, Open in Cex", true },
             { C::Ended{ soon }, { 432, 44 }, "Stop now, Keep recording" },
             { C::Ended{}, { 436, 44 }, "Stop now, Keep recording" },
             { C::Offer{ "Zoom call detected", "Zoom" }, { 334, 44 }, "Dismiss, Record, More" },
             { C::Offer{ "Record Design sync?", "" }, { 308, 44 }, "Dismiss, Record" },
             { C::Offer{ "Quarterly planning with the platform team and two other teams", "Google Meet" }, { 454, 44 }, "Dismiss, Record, More" },
             { C::Reminder{ "Weekly architecture review", "Starts in 3m", true }, { 484, 44 }, "Dismiss, Record, Join" },
             { C::Reminder{ "Standup", "Starts now" }, { 302, 44 }, "Dismiss, Record" },
             { C::Saving{}, { 162, 44 }, "" },
             { C::Saved{ "Design sync", 1'842'000 }, { 424, 44 }, "Dismiss, Open in Cex, Copy transcript, Copy prompt" },
         }) {
        for (const Corner corner : { Corner::top_left, Corner::top_right, Corner::bottom_left, Corner::bottom_right }) {
            CapsuleStage s(content, corner);
            if (open) s.point(s.pill().center());
            const bool     right = corner == Corner::top_right || corner == Corner::bottom_right, bottom = corner == Corner::bottom_left || corner == Corner::bottom_right;
            constexpr auto r     = C::kRoom;
            CHECK(s.pill() == ui::Rect{ right ? 640 - r.right - size.w : r.left, bottom ? 320 - r.bottom - size.h : r.top, size.w, size.h });
            CHECK_EQ(s.pill().w, size.w);
            CHECK(!s.capsule.moving() && s.capsule.alpha() == 1);
            std::vector<std::string_view> labels;
            const auto &                  nodes = s.stage.ui().nodes();
            for (size_t i = 0; i < nodes.size(); ++i) {
                if (nodes[i].role != "text") labels.push_back(nodes[i].label);
                CHECK(s.pill().intersect(nodes[i].rect) == nodes[i].rect);
                for (size_t k = 0; k < i; ++k) CHECK(!nodes[i].rect.touches(nodes[k].rect));
            }
            CHECK_EQ(join(labels, ", "), buttons);
        }
    }
}
TEST("the capsule tells VoiceOver what it shows") {
    const auto   start = Clock::now() - std::chrono::seconds(66);
    CapsuleStage s(Capsule::Recording{ start });
    const auto   tells = [&](std::string_view label, std::string_view value) {
        const auto * n = s.stage.find(label);
        return n && n->role == "text" && n->value == value;
    };
    CHECK(tells("Recording", "1:07"));
    s.show(Capsule::Recording{ .since = start, .paused = true, .warning = "Microphone is silent" }), CHECK(tells("Recording paused", "1:08"));
    s.show(Capsule::Ended{ s.now + 30s }), CHECK(tells("Call ended", "Stops in 29 s"));
    s.show(Capsule::Ended{}), CHECK(tells("Call ended", "Still recording"));
    s.show(Capsule::Saving{}), CHECK(tells("Saving transcript…", ""));
    s.show(Capsule::Saved{ "", 62'000 }), CHECK(tells("Meeting", "1:02"));
    s.show(Capsule::Reminder{ "Standup", "Starts in 4m" }), CHECK(tells("Standup", "Starts in 4m"));
    s.show(Capsule::Recording{ .since = start, .warning = "Microphone is silent" }), CHECK(tells("Microphone is silent", "1:14"));
}
TEST("the pointer opens a recording, and a click keeps it open") {
    CapsuleStage    s(Capsule::Recording{ Clock::now() });
    const ui::Point in = s.pill().center(), out{ 600, 300 };
    const auto      open = [&] { return s.pill().size() == ui::Size{ 272, 193 }; };
    CHECK(!open());
    s.point(in), CHECK(open());
    s.point(out), CHECK(!open());

    s.point(in);
    s.stage.click(in), s.point(out);  // The click closes an open card, and it stays closed under the pointer.
    CHECK(!open());
    s.point(in), CHECK(open());
    s.stage.click(in), s.run(1), CHECK(!open());
    s.stage.click(in), s.point(out), CHECK(open());  // The second click keeps it open without the pointer.
    s.stage.click(in), s.run(1), CHECK(!open());

    // The lower part of an open card is still inside, and a new content under the pointer does not open.
    s.point(out), s.point(in), s.point({ in.x, in.y + 160 }), CHECK(open());
    s.show(Capsule::Saved{ "Sync" }), s.show(Capsule::Recording{ Clock::now() }), CHECK(!open());
    s.point(out), s.point(in), CHECK(open());
}
TEST("a click on Record does not open the card under the pointer") {
    for (const Corner corner : { Corner::top_left, Corner::top_right }) {
        CapsuleStage    s(Capsule::Offer{ "Zoom call detected", "Zoom" }, corner);
        const ui::Point record = s.stage.find("Record")->rect.center();
        s.point(record), s.stage.click(record);
        CHECK(s.took(Capsule::Action::record));
        // The pointer can still be on the smaller glass.
        s.show(Capsule::Recording{ s.now }), CHECK_EQ(s.pill().h, 36.f);
        s.point(s.pill().center()), CHECK_EQ(s.pill().h, corner == Corner::top_left ? 193.f : 36.f);
        s.point({ 320, 300 }), s.point(s.pill().center()), CHECK_EQ(s.pill().h, 193.f);
    }
}
TEST("buttons of the capsule") {
    using enum Capsule::Action;
    CapsuleStage s(Capsule::Recording{ Clock::now() });
    s.point(s.pill().center());
    const auto rect = [&](std::string_view label) { return s.stage.find(label)->rect; };
    s.stage.click(rect("Pause").center()), CHECK(s.took(pause));
    s.stage.click(rect("Copy transcript").center()), CHECK(s.took(copy_text));
    s.run(0.1), CHECK(s.stage.find("Copied") && !s.stage.find("Copy transcript") && s.stage.find("Copy agent prompt") && s.stage.find("Open in Cex"));
    s.run(1.6), CHECK(s.stage.find("Copy transcript") && !s.stage.find("Copied"));

    // A swipe over a button is not a click.
    const ui::Point p = rect("Stop").center();
    s.stage.send({ .kind = ui::Event::Kind::down, .at = p, .clicks = 1 });
    s.stage.pointer({ p.x + 9, p.y });
    s.stage.send({ .kind = ui::Event::Kind::up, .at = { p.x + 9, p.y } });
    CHECK(s.actions.empty());

    s.show(Capsule::Saved{ "Sync", 1000 });
    for (const auto & [label, action] : { std::pair("Copy transcript", copy_text), { "Copy prompt", copy_prompt }, { "Open in Cex", Capsule::Action::open }, { "Dismiss", dismiss } })
        s.stage.click(rect(label).center()), CHECK(s.took(action));
}
TEST("the parts of the card take clicks when they show") {
    // Clicks a button of the growing card when the glass has this height.
    const auto works = [](float height, std::string_view label) {
        CapsuleStage s(Capsule::Recording{ Clock::now() });
        s.stage.pointer(s.pill().center());
        for (int i = 0; i < 60 && s.pill().h < height; ++i) s.run(1.0 / 60);
        const auto * n = s.stage.find(label);
        if (n) s.stage.click(n->rect.center());
        return !s.actions.empty();
    };
    CHECK(!works(60, "Stop") && works(130, "Stop"));  // The glass uncovers the buttons before the rows.
    CHECK(!works(120, "Copy transcript") && works(150, "Copy transcript") && !works(150, "Open in Cex") && works(185, "Open in Cex"));
}
TEST("the rules of an offer") {
    using enum Capsule::Action;
    Capsule::Offer offer{ .title = "Google Meet call detected", .app = "Google Meet" };
    CapsuleStage   s(offer);
    CHECK(s.stage.press("More") && s.took(read_rules));
    s.run(1), CHECK(s.stage.find("Always record") && s.stage.find("Don’t offer") && !s.stage.find("Record") && s.pill().w == 362);
    CHECK(s.stage.press("Back") && s.took(leave_rules));
    s.run(1), CHECK(s.stage.find("Record") && !s.stage.find("Back"));

    // The name of the meeting arrives, and the capsule goes back to the question.
    CHECK(s.stage.press("More") && s.took(read_rules));
    offer.title = "Design sync", s.show(offer);
    CHECK(s.took(leave_rules) && s.stage.find("Record"));

    offer.always = false, s.show(offer);
    CHECK(s.stage.press("More"));
    s.run(1), CHECK(!s.stage.find("Always record") && s.stage.find("Don’t offer"));
}
TEST("the old content of the capsule dissolves, and it takes no clicks") {
    CapsuleStage    s(Capsule::Offer{ "Zoom call detected", "Zoom" });
    const ui::Point record = s.stage.find("Record")->rect.center();
    s.capsule.show(Capsule::Saving{}), s.run(0.04);
    CHECK(s.pill().w > 162 && s.pill().w < 334);  // The walls are on their way.
    s.stage.click(record);
    CHECK(s.actions.empty() && s.stage.find("Record"));
    s.run(1), CHECK(!s.stage.find("Record") && s.pill().w == 162);
}
TEST("a saved meeting stays for 15 seconds, and the pointer stops the time") {
    CapsuleStage s(Capsule::Saved{ "Design sync", 1000 });
    const auto   dismissed = [&](double seconds) {
        s.run(seconds);
        run_until([] { return false; }, 0.01);
        return !s.actions.empty();
    };
    CHECK(!dismissed(12));
    s.point(s.pill().center());
    CHECK(!dismissed(30));
    s.point({ 600, 300 });
    CHECK(!dismissed(0.5) && dismissed(2));
}
TEST("the capsule without movement needs no frames") {
    CapsuleStage offer(Capsule::Offer{ "Zoom call detected", "Zoom" }), recording(Capsule::Recording{ Clock::now() }), paused(Capsule::Recording{ .since = Clock::now(), .paused = true });
    CHECK(!offer.wait() && paused.wait() > 100ms);  // Only the time of the recording changes.
    CHECK(recording.wait() == 33ms);                // The light breathes after the start, and after each word.
    recording.run(14), CHECK(recording.wait() > 100ms);
    CHECK(!recording.capsule.hear(0, 0) && recording.capsule.hear(0, 0.1f));
    recording.run(0.1);
    CHECK(recording.wait() == 33ms && !recording.stage.ui().next_area().empty() && !recording.capsule.hear(0.1f, 0));
    recording.run(14), CHECK(recording.wait() > 100ms);
    CHECK(!paused.capsule.hear(0.1f, 0.1f) && !offer.capsule.hear(0.1f, 0.1f));

    offer.capsule.hide(), offer.run(1);
    CHECK(offer.capsule.gone() && !offer.wait() && offer.stage.ui().nodes().empty());
}
TEST("the capsule goes away as a drop") {
    CapsuleStage s(Capsule::Recording{ Clock::now() });
    s.point(s.pill().center());
    CHECK_EQ(s.pill().h, 193.f);
    s.capsule.hide();
    CHECK(!s.capsule.hear(0.2f, 0.2f));
    float tall = 193, wide = 272, alpha = 1;
    for (int i = 0; i < 60 && !s.capsule.gone(); ++i) {
        s.run(1.0 / 60);
        if (s.capsule.gone()) break;
        CHECK(s.pill().h <= tall && s.pill().w <= wide + 1 && s.capsule.alpha() <= alpha && s.pill().right() < 640 && s.pill().x == 44);
        tall = s.pill().h, wide = s.pill().w, alpha = s.capsule.alpha();
        if (i < 3) CHECK_EQ(alpha, 1.f);          // First the glass becomes a pill,
        if (i < 2) CHECK(tall < 193 && s.stage.find("Stop"));
        s.stage.click({ 100, 90 });               // and it takes no clicks.
    }
    CHECK(s.capsule.gone() && s.actions.empty() && tall < 45 && wide < 70 && alpha < 0.1f);

    // A new content stops the way out.
    s.show(Capsule::Offer{ "Zoom call detected", "Zoom" });
    s.capsule.hide(), s.run(0.1), CHECK(s.pill().w < 334);
    s.show(Capsule::Offer{ "Zoom call detected", "Zoom" });
    CHECK(s.pill().w == 334 && s.capsule.alpha() == 1 && s.stage.press("Record") && s.took(Capsule::Action::record));
}
TEST("without motion, the capsule only fades") {
    CapsuleStage s(Capsule::Offer{ "Zoom call detected", "Zoom" });
    s.capsule.still = true;
    s.show(Capsule::Offer{ "Zoom call detected", "Zoom" });
    const auto still = [&](ui::Rect at) {
        for (int i = 0; i < 6; ++i) {
            s.run(1.0 / 60);
            if (!s.capsule.gone()) CHECK(s.pill() == at);
        }
    };
    s.capsule.show(Capsule::Saving{}), still({ 44, 34, 162, 44 });
    s.capsule.hide(), still({ 44, 34, 162, 44 }), CHECK(s.capsule.alpha() < 0.9f);
    s.run(1), CHECK(s.capsule.gone());
}
TEST("the light of the capsule") {
    CapsuleStage s(Capsule::Offer{ "Zoom call detected", "Zoom" });
    bool         ready = false;
    s.capsule.prepare([&] { ready = true; });
    if (!CHECK(run_until([&] { return ready; }))) return;
    // The color on the left end, minus the color of clear glass there.
    const auto left = [&](int channel) {
        s.stage.send({});
        const auto all = s.stage.pixels();
        const auto at  = [&](int shift) { return static_cast<int>(all[static_cast<size_t>(s.pill().center().y) * 640 + 46] >> shift & 255); };
        return at(channel) - at(16);
    };
    const auto red = [&] { return left(0); };
    s.run(1), CHECK(std::abs(red()) < 12);
    s.show(Capsule::Recording{ s.now }), s.run(2), CHECK(red() > 60);
    s.run(14), CHECK(red() > 40 && s.wait() > 100ms);  // It rests, and it needs no frames.
    const int quiet = red();
    for (int i = 0; i < 20; ++i) s.capsule.hear(0, 0.3f), s.run(0.05);
    CHECK(red() > quiet + 10);                         // It follows the call too.
    s.show(Capsule::Recording{ .since = s.now, .paused = true }), s.run(1);
    CHECK(red() > 40 && left(8) > 20 && s.wait() > 100ms);  // Amber.
    s.show(Capsule::Recording{ s.now }), s.run(2);
    s.capsule.hide();
    int before = red();
    for (int i = 0; i < 12 && !s.capsule.gone(); ++i) s.run(1.0 / 60), CHECK(red() <= before + 3), before = red();  // No red light at the end.
    s.run(1), CHECK(s.capsule.gone());
}
TEST("the capsule keeps to its corner") {
    const ui::Rect screen{ 0, 25, 1440, 875 };
    CapsulePlace   place;
    place.screen.visible = screen;
    const auto at = [&](Corner c, ui::Size size) {
        place.corner = c;
        return place.pill(size);
    };
    CHECK(at(Corner::top_left, { 200, 44 }) == ui::Rect{ 12, 37, 200, 44 } && at(Corner::top_right, { 200, 44 }) == ui::Rect{ 1228, 37, 200, 44 });
    CHECK(at(Corner::bottom_left, { 200, 44 }) == ui::Rect{ 12, 844, 200, 44 } && at(Corner::bottom_right, { 200, 44 }) == ui::Rect{ 1228, 844, 200, 44 });
    place.screen.visible = { 100, 0, 180, 400 };  // The start of the pill shows on a narrow screen.
    CHECK_EQ(at(Corner::top_right, { 200, 44 }).x, 100.f);
}
TEST("a throw sends the capsule to another corner") {
    const ui::Size         size{ 200, 44 };
    std::vector<ui::Screen> screens{ { .frame = { 0, 0, 1440, 900 }, .visible = { 0, 25, 1440, 875 }, .id = 1 }, { .frame = { 1440, 0, 1000, 900 }, .visible = { 1440, 25, 1000, 875 }, .id = 2 } };
    const auto thrown = [&](ui::Point way, double time, double wait = 0, bool still = false) {
        CapsulePlace place;
        place.screen = screens[0];
        for (int i = 0; i <= 10; ++i) place.pull({ way.x * float(i) / 10, way.y * float(i) / 10 }, time * i / 10);
        CHECK(place.pill(size) == ui::Rect{ 12 + way.x, 37 + way.y, 200, 44 });
        place.drop(size, screens, time + wait, still);
        return place;
    };
    CHECK(thrown({ 40, 0 }, 0.02).corner == Corner::top_right);
    CHECK(thrown({ 50, 60 }, 0.02).corner == Corner::bottom_left || thrown({ 50, 60 }, 0.02).corner == Corner::bottom_right);
    CHECK(thrown({ 0, 60 }, 0.02).corner == Corner::bottom_left);
    CHECK(thrown({ 40, 0 }, 0.02, 1).corner == Corner::top_left);  // The pointer waited.
    CHECK(thrown({ 40, 0 }, 2).corner == Corner::top_left && thrown({ 800, 500 }, 2).corner == Corner::bottom_right);

    // It slides without a jump, and it ends exactly in the corner.
    CapsulePlace place = thrown({ 40, 0 }, 0.02);
    CHECK(place.pill(size) == ui::Rect{ 52, 37, 200, 44 });
    int steps = 0;
    for (float x = 52; place.step(1 / 120.f); x = place.pill(size).x) CHECK(place.pill(size).x >= x && ++steps < 200);
    CHECK(place.pill(size) == ui::Rect{ 1228, 37, 200, 44 } && steps > 30);

    // Without animations, and on the way to another screen, it jumps.
    CHECK(thrown({ 40, 0 }, 0.02, 0, true).pill(size) == ui::Rect{ 1228, 37, 200, 44 });
    const CapsulePlace other = thrown({ 1100, 0 }, 0.05);
    CHECK(other.screen.id == 2 && other.pill(size).y == 37 && other.pill(size).x > 1440);
}
// A real panel. It never comes to the screen, so the test draws it.
TEST("the window of the capsule") {
    [NSApplication sharedApplication];
    const Method show = class_getInstanceMethod(NSClassFromString(@"CexPanel"), @selector(orderFrontRegardless));
    const IMP    real = method_setImplementation(show, imp_implementationWithBlock(^(NSWindow *) {}));
    const Defer  back([&] { method_setImplementation(show, real); });
    const auto   panel = [] {
        for (NSWindow * w in NSApp.windows)
            if ([w.title isEqualToString:@"Cex Meeting"] && [w.contentView isKindOfClass:NSClassFromString(@"CexView")]) return w;  // A closed one has no view.
        return static_cast<NSWindow *>(nil);
    };
    // Draws one frame. True if the pill shows.
    const auto draw = [&] {
        @autoreleasepool {
            NSView * const           view = panel().contentView;
            NSBitmapImageRep * const rep  = [view bitmapImageRepForCachingDisplayInRect:view.bounds];
            [view cacheDisplayInRect:view.bounds toBitmapImageRep:rep];
            run_until([] { return false; }, 0.01);
            return [rep colorAtX:rep.pixelsWide / 2 y:rep.pixelsHigh / 2].alphaComponent > 0.9;
        }
    };
    // The pill stands 12 points from this corner at the right side of its screen.
    const auto stands_in = [&](Corner corner) {
        const NSRect   f = panel().frame, screen = NSScreen.screens.firstObject.frame;
        const ui::Rect frame{ float(f.origin.x), float(NSMaxY(screen) - NSMaxY(f)), float(f.size.width), float(f.size.height) }, room = ui::screen_at(frame.center()).visible;
        constexpr auto r = Capsule::kRoom;
        return frame.right() - r.right == room.right() - 12 && (corner == Corner::top_right ? frame.y + r.top == room.y + 12 : frame.bottom() - r.bottom == room.bottom() - 12);
    };

    FakeMac       mac;
    CapsuleWindow window(mac.settings, mac.calls, mac.meetings);
    CHECK(!panel());
    mac.users.f({ kZoom }), mac.wait(2s);
    if (!CHECK(panel())) return;
    CHECK(!panel().canBecomeKeyWindow && !panel().visible && panel().level >= NSStatusWindowLevel && panel().sharingType == NSWindowSharingNone);
    CHECK(!panel().opaque && !panel().hasShadow && (panel().styleMask & NSWindowStyleMaskNonactivatingPanel));
    CHECK(run_until([&] { return draw(); }) && stands_in(Corner::top_right));
    mac.set([](Settings & s) { s.meeting_capsule_corner = Corner::bottom_right; });
    CHECK(run_until([&] { return draw() && stands_in(Corner::bottom_right); }));
    CHECK(mac.press(Capsule::Action::dismiss));
    CHECK(panel() && run_until([&] { return draw(), !panel(); }));
}
// --- All parts together, on a fake Mac ------------------------------------------------------------------------------

TEST("nothing listens without the setting") {
    FakeMac mac;
    CHECK(mac.users && mac.calendar && !mac.huddle && !mac.calls.next_step() && !mac.calls.capsule());
    mac.allowed = false, mac.calls.update();
    CHECK(mac.users && !mac.calendar);
    mac.set([](Settings & s) { s.meetings_enabled = false; });
    CHECK(!mac.users && !mac.calendar && !mac.huddle && !mac.calls.next_step() && !mac.calls.capsule());

    // The user can record without it.
    CHECK(mac.calls.record());
    CHECK(mac.meetings.recording() && mac.shows<Capsule::Recording>());
    mac.finish();
    CHECK(!mac.users && !mac.calls.next_step() && !mac.calls.capsule());
}
TEST("the recording of an offer has the name of the call") {
    FakeMac mac;
    mac.pages[kBrave.browser] = { "https://meet.google.com/abc-defg-hij", "Meet - Design sync - Brave" };
    mac.users.f({ kBrave });
    CHECK(!mac.calls.capsule());
    mac.wait(2s);
    CHECK(mac.shows<Capsule::Offer>() == Capsule::Offer{ "Design sync", "Google Meet" });
    CHECK(mac.press(Capsule::Action::record));
    if (!CHECK(mac.meetings.recording())) return;
    const Meeting & m = *mac.meetings.current();
    CHECK(m.title == "Design sync" && m.app == "Google Meet" && m.title_source == TitleSource::call);
    CHECK(!mac.calls.offer() && mac.shows<Capsule::Recording>() == Capsule::Recording{ mac.shows<Capsule::Recording>()->since, "Design sync" });

    CHECK(mac.press(Capsule::Action::mute) && mac.press(Capsule::Action::pause));
    CHECK(mac.shows<Capsule::Recording>()->paused && mac.shows<Capsule::Recording>()->muted);
    mac.set([](Settings & s) { s.meetings_indicator = false; });
    CHECK(!mac.calls.capsule());
    CHECK(mac.press(Capsule::Action::stop) && !mac.meetings.recording());
}
TEST("the calendar gives a name to a recording") {
    FakeMac mac;
    CalendarEvent now = event("1", mac.wall() - 60'000, mac.wall() + 600'000);
    now.title         = "Planning";
    mac.calendar.f({ now });
    mac.users.f({ kZoom });
    mac.wait(2s);
    CHECK_EQ(mac.shows<Capsule::Offer>().value_or(Capsule::Offer{}).title, "Zoom call detected");
    CHECK(mac.press(Capsule::Action::record));
    CHECK(mac.meetings.current()->title == "Planning" && mac.meetings.current()->app == "Zoom" && mac.meetings.current()->title_source == TitleSource::calendar);
    mac.finish();
    CHECK(mac.calls.record());
    CHECK(mac.meetings.current()->title == "Planning" && mac.meetings.current()->app.empty());
}
TEST("the rules of the capsule") {
    FakeMac mac;
    mac.users.f({ kZoom });
    mac.wait(2s);
    CHECK(mac.press(Capsule::Action::read_rules));
    mac.wait(60s);
    CHECK(mac.calls.offer());
    CHECK(mac.press(Capsule::Action::leave_rules));
    mac.wait(20s);
    CHECK(!mac.calls.offer());

    // The microphone must be free for a minute before the next offer.
    mac.users.f({}), mac.wait(61s), mac.users.f({ kZoom }), mac.wait(2s);
    CHECK(mac.press(Capsule::Action::never) && !mac.calls.capsule());
    CHECK(policy_of(*mac.settings, kZoom) == MeetingPolicy::never_offer);
    mac.users.f({}), mac.wait(61s), mac.users.f({ kZoom, kSlack }), mac.wait(20s);
    CHECK_EQ(mac.shows<Capsule::Offer>().value_or(Capsule::Offer{}).app, kSlack.label);
    CHECK(mac.press(Capsule::Action::always) && mac.meetings.current()->app == "Slack huddles");
    CHECK(policy_of(*mac.settings, kSlack) == MeetingPolicy::always_record);
}
TEST("a call with the rule always record needs no question") {
    FakeMac mac([](Settings & s) { s.meetings_policy = MeetingPolicy::always_record, s.meetings_stop_on_end = true; });
    mac.users.f({ kZoom });
    mac.wait(2s);
    CHECK(mac.meetings.recording() && mac.meetings.current()->app == "Zoom");
    mac.users.f({});
    mac.wait(3s);
    const auto end = mac.shows<Capsule::Ended>();
    CHECK(end && end->stop_at == mac.now + 30s);
    mac.wait(29s);
    CHECK(mac.meetings.recording());
    mac.wait(1s);
    CHECK(!mac.meetings.recording());

    // Without sound, no recording starts. A headset can come later, so the app tries again during the call.
    CHECK(run_until([&] { return !mac.meetings.current(); }));
    mac.microphone = false;
    mac.wait(61s), mac.users.f({ kZoom }), mac.wait(6s);
    CHECK(!mac.meetings.current() && !mac.calls.capsule());
    mac.microphone = true;
    mac.wait(2s);
    CHECK(mac.meetings.recording());
}
TEST("the user keeps a recording after the call") {
    FakeMac mac([](Settings & s) { s.meetings_stop_on_end = true; });
    mac.users.f({ kZoom }), mac.wait(2s);
    CHECK(mac.press(Capsule::Action::record));
    mac.users.f({ kZoom }), mac.wait(5s), mac.users.f({}), mac.wait(3s);
    CHECK(mac.shows<Capsule::Ended>());
    CHECK(mac.press(Capsule::Action::keep) && mac.shows<Capsule::Recording>());
    mac.wait(10min);
    CHECK(mac.meetings.recording());
}
TEST("the settings know each call that Cex saw") {
    FakeMac    mac([](Settings & s) { s.meetings_policy = MeetingPolicy::never_offer; });
    const auto rows = [&] {
        std::string out;
        for (const CallRule & r : mac.calls.rules())
            if (r.seen_ms) out += r.label + ' ';
        return out;
    };
    mac.pages["com.brave.Browser"] = { "https://meet.google.com/abc-defg-hij", "" };
    mac.users.f({ kZoom }), mac.wait(1s), mac.users.f({ kBrave }), mac.wait(1s);
    CHECK_EQ(rows(), "Google Meet Zoom ");  // Also without an offer, so that the user can change the rule.
    // Another page can be anything, so it needs an offer.
    mac.pages["com.brave.Browser"] = { "https://board.example/x", "" };
    mac.users.f({}), mac.wait(5min), mac.users.f({ kBrave }), mac.wait(1min);
    CHECK_EQ(rows(), "Google Meet Zoom ");
    mac.set([](Settings & s) { s.meetings_policy = MeetingPolicy::ask; });
    mac.wait(1min);
    CHECK_EQ(rows(), "board.example Google Meet Zoom ");
    mac.set([](Settings & s) { s.meetings_enabled = false; });
    CHECK_EQ(mac.calls.rules().size(), 5u);
}
TEST("the user can turn the reminders off") {
    FakeMac mac([](Settings & s) { s.meetings_reminder = false; });
    mac.calendar.f({ event("1", mac.wall() + 60'000, mac.wall() + 40 * 60'000) });
    CHECK(!mac.calls.capsule() && !mac.calls.next_step() && mac.calls.upcoming().size() == 1);
    mac.set([](Settings & s) { s.meetings_reminder = true; });
    CHECK(mac.shows<Capsule::Reminder>());
    mac.set([](Settings & s) { s.meetings_reminder = false; });
    CHECK(!mac.calls.capsule());
}
TEST("a reminder starts a recording or opens the call") {
    FakeMac mac;
    auto    soon = event("1", mac.wall() + 10 * 60'000, mac.wall() + 40 * 60'000), later = event("2", mac.wall() + 20 * 60'000, mac.wall() + 40 * 60'000);
    soon.link    = "https://zoom.us/j/1";
    mac.calendar.f({ soon, later });
    CHECK(!mac.calls.capsule() && mac.calls.next_step() == mac.now + 5min);
    CHECK_EQ(mac.calls.upcoming().size(), 2u);
    mac.wait(5min);
    CHECK(mac.shows<Capsule::Reminder>() == Capsule::Reminder{ "Event 1", "Starts in 5m", true });
    mac.wait(1min);
    CHECK_EQ(mac.shows<Capsule::Reminder>().value_or(Capsule::Reminder{}).start, "Starts in 4m");
    CHECK(mac.press(Capsule::Action::join) && mac.urls == std::vector<std::string>{ "https://zoom.us/j/1" });
    CHECK(mac.press(Capsule::Action::dismiss) && !mac.calls.capsule());
    mac.wait(9min);
    CHECK(mac.shows<Capsule::Reminder>() == Capsule::Reminder{ "Event 2", "Starts in 5m", false });
    CHECK(mac.press(Capsule::Action::join) && mac.urls.size() == 1);

    // An offer is more important. Without it, the reminder comes back.
    mac.users.f({ kZoom }), mac.wait(2s);
    CHECK(mac.shows<Capsule::Offer>());
    CHECK(mac.press(Capsule::Action::dismiss) && mac.shows<Capsule::Reminder>());
    CHECK(mac.press(Capsule::Action::record));
    CHECK(mac.meetings.current()->title == "Event 2" && mac.meetings.current()->title_source == TitleSource::calendar);
    mac.finish();
    CHECK(mac.shows<Capsule::Saved>());
}
TEST("the capsule tells that the last words become text") {
    FakeMac mac([](Settings & s) { s.meetings_indicator = false; });
    CHECK(mac.calls.record() && !mac.calls.capsule());  // The setting hides only the recording.
    mac.slow = true, mac.speak();
    mac.users.f({ kZoom });
    CHECK(mac.meetings.stop() && mac.shows<Capsule::Saving>());
    mac.wait(2s), CHECK(mac.shows<Capsule::Saving>());  // An offer waits.

    // It becomes the saved meeting in one step, so the glass does not start to go away.
    std::vector<std::pair<size_t, uint64_t>> shown;
    uint64_t                                 turn = 0;
    const auto _ = mac.calls.changed.connect([&] {
        const auto c = mac.calls.capsule();
        shown.push_back({ c ? c->index() : std::variant_npos, turn });
    });
    mac.users.f({}), mac.wait(20s);
    CHECK(mac.shows<Capsule::Saving>());
    shown.clear();
    mac.slow = false;
    CHECK(run_until([&] { return ++turn, mac.shows<Capsule::Saved>().has_value(); }) && mac.shows<Capsule::Saved>()->length_ms > 0);
    for (size_t i = 1; i < shown.size(); ++i)
        if (shown[i - 1].first == std::variant_npos) CHECK_EQ(shown[i - 1].second, shown[i].second);
    CHECK(!shown.empty() && shown.back().first == Capsule::Content(Capsule::Saved()).index());
}
TEST("a saved meeting can go to the clipboard and to the window") {
    FakeMac mac;
    CHECK(mac.calls.record());
    mac.finish();
    const auto saved = mac.shows<Capsule::Saved>();
    CHECK(saved && !saved->title.empty());
    const std::string id = mac.meetings.list()[0].id;
    CHECK(mac.press(Capsule::Action::copy_text) && clipboard::text().contains("Hello there"));
    CHECK(mac.press(Capsule::Action::copy_prompt) && clipboard::text().contains(id));
    CHECK(mac.press(Capsule::Action::open) && mac.opened == std::vector{ id });
    CHECK(!mac.calls.capsule());

    // The next thing replaces it, and it does not come back.
    CHECK(mac.calls.record());
    mac.finish();
    CHECK(mac.shows<Capsule::Saved>());
    mac.users.f({ kZoom }), mac.wait(2s);
    CHECK(mac.press(Capsule::Action::dismiss) && !mac.calls.capsule());
}
TEST("a side of the call that gives no sound") {
    const auto play = [](FakeMac & mac, MeetingTrack t, float loud) {
        const std::vector<float> pcm(320, loud);
        mac.sound[std::to_underlying(t)]({ .pcm = pcm });
        (void) run_until([] { return false; }, 0.01);  // The first sound comes to `Calls` a moment later.
        return mac.calls.silence();
    };
    const auto you = MeetingTrack::microphone, others = MeetingTrack::system;
    const auto warning = [](const FakeMac & mac) { return mac.shows<Capsule::Recording>()->warning; };
    {
        // Another app has the microphone, so Cex gets only zeros.
        FakeMac mac;
        mac.users.f({ kZoom }), mac.wait(2s);
        CHECK(mac.press(Capsule::Action::record) && play(mac, you, 0) == Silence::none);
        mac.wait(10s), CHECK(play(mac, you, 0) == Silence::none && warning(mac).empty());
        mac.wait(10s), CHECK(play(mac, you, 0) == Silence::microphone && warning(mac) == "Microphone is silent");
        CHECK(play(mac, others, 0.2f) == Silence::microphone);
        mac.users.f({}), CHECK(mac.calls.silence() == Silence::none);  // Now no app has it.
        mac.users.f({ kZoom }), CHECK(mac.calls.silence() == Silence::microphone);
        // The noise of a quiet room is a sound. After it, silence is a mute of the hardware, or a noise gate.
        CHECK(play(mac, you, 1e-5f) == Silence::none && warning(mac).empty());
        mac.wait(10min), CHECK(play(mac, you, 0) == Silence::none);
        CHECK(!mac.calls.next_step());
    }
    {
        // A microphone without blocks is silent too. In a recording without a call, the user perhaps wants no microphone.
        FakeMac mac;
        CHECK(mac.calls.record());
        mac.wait(1min), CHECK(mac.calls.silence() == Silence::none);
        mac.users.f({ kZoom }), CHECK(mac.calls.silence() == Silence::microphone);
        CHECK(mac.meetings.stop() && mac.calls.silence() == Silence::none);
    }
    {
        // Without the permission, macOS gives silence in place of the sound of the others.
        FakeMac mac;
        mac.hears = false;
        CHECK(mac.calls.record() && play(mac, you, 0.2f) == Silence::none);
        mac.wait(16s), CHECK(mac.calls.silence() == Silence::others && warning(mac) == "Can’t hear the call");
        mac.hears = true, mac.calls.update();
        CHECK(mac.calls.silence() == Silence::none);  // The others are quiet for a long time in many calls.
        mac.hears = false, mac.calls.update(), CHECK(mac.calls.silence() == Silence::others);
        CHECK(play(mac, others, 0.2f) == Silence::none);  // The sound tells more than the answer of macOS.
    }
}
TEST("the last transcript goes to the clipboard") {
    FakeMac    mac;
    const auto copy = [&] {
        clipboard::copy("nothing");
        wait_for([](const Calls & calls) -> Task<bool> {
            co_await calls.copy_last();
            co_return true;
        }(mac.calls));
        return clipboard::text();
    };
    CHECK_EQ(copy(), "nothing");
    CHECK(mac.calls.record());
    const std::string first = mac.meetings.current()->id;
    mac.finish();
    CHECK(copy().contains("Hello there"));
    ::usleep(2000);  // Another id.
    CHECK(mac.calls.record());
    CHECK(copy().contains("Hello there"));  // The new one has no words yet.
    CHECK(wait_for([](Meetings & m, std::string id) -> Task<Result<Meeting>> { co_return co_await m.edit([id](const MeetingLibrary & l) { return l.rename(id, "The first one"); }); }(mac.meetings, first)));
    CHECK(copy().contains("The first one"));
    mac.speak();
    mac.speak();
    CHECK(mac.meetings.stop() && run_until([&] { return !mac.meetings.current(); }));
    CHECK(copy().contains("Hello there") && !copy().contains("The first one"));
}
TEST("actions without their content do nothing") {
    FakeMac mac;
    using enum Capsule::Action;
    for (const auto a : { Capsule::Action::record, dismiss, read_rules, leave_rules, always, never, join, keep, pause, mute, Capsule::Action::open }) CHECK(mac.press(a));
    for (const auto a : { stop, copy_prompt, copy_text }) CHECK(!mac.press(a));
    CHECK(!mac.meetings.current() && mac.urls.empty() && mac.opened.empty() && !mac.calls.capsule() && !mac.calls.next_step());
}
TEST("the page of a browser") {
    FakeMac mac;
    const auto age = [&] { return mac.now - mac.reads.back(); };
    mac.users.f({ kZoom });
    CHECK(mac.reads.empty());

    // The browser gets a page some time after the microphone.
    mac.users.f({ kBrave }), mac.wait(5s);
    CHECK(mac.reads.size() == 6 && !mac.calls.offer());
    mac.pages[kBrave.browser] = { "https://meet.google.com/abc-defg-hij", "Meet - abc-defg-hij" };
    mac.wait(3s);
    CHECK_EQ(mac.shows<Capsule::Offer>().value_or(Capsule::Offer{}).title, "Google Meet call detected");
    mac.pages[kBrave.browser].title = "Meet - Design sync";
    mac.wait(2s);
    CHECK_EQ(mac.shows<Capsule::Offer>().value_or(Capsule::Offer{}).title, "Design sync");

    // Nobody waits for the page after that, so the app looks at it less often, and not during a recording.
    CHECK(mac.press(Capsule::Action::dismiss));
    mac.wait(60s);
    const size_t before = mac.reads.size();
    mac.wait(60s);
    CHECK_EQ(mac.reads.size() - before, 6u);
    CHECK(age() <= 10s);
    CHECK(mac.calls.record());
    mac.wait(60s);
    CHECK(age() >= 60s);
    mac.finish();
    mac.users.f({});
    CHECK(!mac.calls.next_step());
}
TEST("a slow browser gets one question at a time") {
    FakeMac                  mac;
    std::vector<Fn<void(Page)>> asked;
    Listener<std::vector<Call>> users;
    auto calls = std::make_unique<Calls>(mac.settings, mac.meetings, CallHost{
        .microphone_users = [&](auto f) { return users.connect(std::move(f)); },
        .read_page        = [&](const std::string &, auto done) { asked.push_back(std::move(done)); },
        .huddle           = [](auto) { return Subscription(); },
        .calendar         = [](auto) { return Subscription(); },
        .now              = [&] { return mac.now; },
        .now_ms           = [&] { return mac.wall(); },
    });
    users.f({ kBrave });
    for (int i = 0; i < 5; ++i) mac.now += 1s, calls->update();
    CHECK_EQ(asked.size(), 1u);
    asked[0]({}), mac.now += 1s, calls->update();
    CHECK_EQ(asked.size(), 2u);
    users.f({});
    asked[1]({ "https://meet.google.com/abc-defg-hij", "" });
    CHECK(!calls->next_step());
    users.f({ kBrave });
    calls.reset();
    asked[2]({});
}
TEST("the names of a huddle come only while it runs in the recording") {
    FakeMac mac;
    mac.users.f({ kSlack }), mac.wait(20s);
    CHECK(!mac.huddle);
    CHECK(mac.press(Capsule::Action::record) && mac.huddle);
    mac.set([](Settings & s) { s.meetings_speaker_names = false; });
    CHECK(!mac.huddle);
    mac.set([](Settings & s) { s.meetings_speaker_names = true; });
    CHECK(mac.huddle);
    mac.finish();
    CHECK(!mac.huddle);

    // The user starts a recording before the huddle.
    mac.users.f({});
    CHECK(mac.calls.record() && !mac.huddle);
    mac.users.f({ kSlack });
    CHECK(mac.huddle);
    mac.users.f({});
    CHECK(!mac.huddle);
    mac.finish();

    // The recording of another call never looks at Slack.
    mac.users.f({}), mac.wait(61s), mac.users.f({ kZoom, kSlack }), mac.wait(2s);
    CHECK(mac.press(Capsule::Action::record) && mac.meetings.current()->app == "Zoom" && !mac.huddle);
}

}  // namespace cex
