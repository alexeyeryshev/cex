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
    Settings s;
    CHECK(policy_of(s, "us.zoom.xos") == MeetingPolicy::ask);
    set_policy(s, "us.zoom.xos", "Zoom", MeetingPolicy::always_record);
    set_policy(s, "teams.live.com", "Teams", MeetingPolicy::never_offer);
    CHECK(policy_of(s, "us.zoom.xos") == MeetingPolicy::always_record && policy_of(s, "com.microsoft.teams2") == MeetingPolicy::never_offer);
    // Older versions had several entries for Microsoft Teams.
    s.meetings_providers.push_back({ "teams.microsoft.com", "Teams", MeetingPolicy::ask });
    set_policy(s, "com.microsoft.teams2", "Microsoft Teams", MeetingPolicy::ask);
    CHECK(s.meetings_providers.size() == 2 && s.meetings_providers[1] == MeetingApp{ "com.microsoft.teams2", "Microsoft Teams", MeetingPolicy::ask });
    // The rules that had the old default follow the new default.
    set_default_policy(s, MeetingPolicy::never_offer);
    CHECK(policy_of(s, "com.microsoft.teams2") == MeetingPolicy::never_offer && policy_of(s, "us.zoom.xos") == MeetingPolicy::always_record && policy_of(s, "other") == MeetingPolicy::never_offer);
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
            if (c.detector.offer()) CHECK(policy_of(c.settings, c.detector.offer()->key) == MeetingPolicy::ask);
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
TEST("only safe web addresses open") {
    const auto link = [](std::string url, std::string place = "") { return call_link({ .url = std::move(url), .location = std::move(place) }); };
    CHECK_EQ(link("  HTTPS://Example.com/Path  "), "HTTPS://Example.com/Path");
    CHECK_EQ(link("http://example.com"), "http://example.com");
    for (const char * bad : { "javascript:alert(1)", "file:///etc/passwd", "https://example.com/a b", "https://", "https:///path", "https://?x", "ftp://example.com", "https://a\x7f" })
        CHECK_EQ(link(bad), "");
    CHECK_EQ(link("javascript:alert(1)", "Join at https://call.example/abc)."), "https://call.example/abc");
    CHECK_EQ(link("", "https:// or https://b.example/2, Room 4"), "https://b.example/2");
    CHECK_EQ(link("file:///tmp/x", "Room 4"), "");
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

// --- The capsule ---------------------------------------------------------------------------------------------------

// A capsule in a stage, with a clock of its own.
struct CapsuleStage {
    using Act = Capsule::Action;
    Capsule::Time    now = Clock::now();
    std::vector<Act> actions;
    Capsule          capsule{ [this](Act a) { return actions.push_back(a), true; }, [this] { return now; } };
    ui::Stage        stage{ [this](ui::Ui & ui) { capsule.draw(ui); }, { 640, 320 }, ui::make_theme(true, false), 1 };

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
    [[nodiscard]] ui::Rect pill() const {
        constexpr auto r = Capsule::kRoom;
        const auto     s = capsule.size_now();
        const bool     right = capsule.corner == Corner::top_right || capsule.corner == Corner::bottom_right, bottom = capsule.corner == Corner::bottom_left || capsule.corner == Corner::bottom_right;
        return { right ? 640 - r.right - s.w : r.left, bottom ? 320 - r.bottom - s.h : r.top, s.w, s.h };
    }
    bool took(Act a) { return std::exchange(actions, {}) == std::vector{ a }; }
};

TEST("each state of the capsule has its size and its buttons in all corners") {
    using C = Capsule;
    const auto soon = Clock::now() + std::chrono::hours(1), before = Clock::now() - std::chrono::seconds(267);
    struct Case {
        C::Content       content;
        ui::Size         size;
        std::string_view buttons;
        bool             hover = false;
    };
    for (const auto & [content, size, buttons, hover] : std::vector<Case>{
             { C::Recording{ before }, { 150, 36 }, "" },
             { C::Recording{ before }, { 252, 244 }, "Stop, Pause, Mute mic, Copy agent prompt, Copy transcript, Open in Cex", true },
             { C::Recording{ before, true, true }, { 252, 244 }, "Stop, Resume, Unmute mic, Copy agent prompt, Copy transcript, Open in Cex", true },
             { C::Ended{ "Slack Huddle", soon }, { 467, 44 }, "Stop now, Keep recording" },
             { C::Ended{ "Zoom" }, { 467, 44 }, "Stop & transcribe, Keep recording" },
             { C::Offer{ .title = "Record Design sync?", .key = "meet.google.com", .page = true }, { 385, 44 }, "Record, Not now, More" },
             { C::Reminder{ "Weekly architecture review", "Starts in 3m", true }, { 512, 44 }, "Dismiss, Record, Join" },
             { C::Reminder{ "Weekly architecture review", "Starts now" }, { 512, 44 }, "Dismiss, Record" },
             { C::Saved{ "Design sync", 1'842'000 }, { 252, 122 }, "Open in Cex, Dismiss, Copy agent prompt, Copy transcript" },
         }) {
        for (const Corner corner : { Corner::top_left, Corner::top_right, Corner::bottom_left, Corner::bottom_right }) {
            CapsuleStage s(content, corner);
            if (hover) s.point(s.pill().center());
            CHECK_EQ(s.capsule.size_now().w, size.w);
            CHECK_EQ(s.capsule.size_now().h, size.h);
            CHECK(!s.capsule.moving());
            std::vector<std::string_view> labels;
            const auto &                  nodes = s.stage.ui().nodes();
            for (size_t i = 0; i < nodes.size(); ++i) {
                labels.push_back(nodes[i].label);
                CHECK(s.pill().inset(3).intersect(nodes[i].rect) == nodes[i].rect);
                for (size_t k = 0; k < i; ++k) CHECK(!nodes[i].rect.touches(nodes[k].rect));
            }
            CHECK_EQ(join(labels, ", "), buttons);
        }
    }
}
TEST("the pointer opens a recording, and a click keeps it open") {
    CapsuleStage    s(Capsule::Recording{ Clock::now() });
    const ui::Point in = s.pill().center(), out{ 600, 300 };
    const auto      open = [&] { return s.capsule.size().h > 100; };
    CHECK(!open());
    s.point(in), CHECK(open());
    s.point(out), CHECK(!open());

    s.point(in);
    s.stage.click(in), s.point(out);  // The click closes an open capsule, and it stays closed under the pointer.
    CHECK(!open());
    s.point(in), CHECK(open());
    s.stage.click(in), s.run(1), CHECK(!open());
    s.stage.click(in), s.point(out), CHECK(open());  // The second click keeps it open without the pointer.
    s.stage.click(in), s.run(1), CHECK(!open());

    // The lower part of an open capsule is still inside, and a new content under the pointer does not open.
    s.point(out), s.point(in), s.point({ in.x, in.y + 180 }), CHECK(open());
    s.show(Capsule::Saved{ "Sync" }), s.show(Capsule::Recording{ Clock::now() }), CHECK(!open());
}
TEST("buttons of the capsule") {
    using enum Capsule::Action;
    CapsuleStage s(Capsule::Recording{ Clock::now() });
    s.point(s.pill().center());
    const auto rect = [&](std::string_view label) { return s.stage.find(label)->rect; };
    s.stage.click(rect("Pause").center()), CHECK(s.took(pause));
    s.stage.click(rect("Copy transcript").center()), CHECK(s.took(copy_text));
    s.run(0.1), CHECK(s.stage.find("Copied transcript") && s.stage.find("Copy agent prompt"));
    s.run(1.6), CHECK(s.stage.find("Copy transcript"));

    // A swipe over a button is not a click.
    const ui::Point p = rect("Stop").center();
    s.stage.send({ .kind = ui::Event::Kind::down, .at = p, .clicks = 1 });
    s.stage.pointer({ p.x + 9, p.y });
    s.stage.send({ .kind = ui::Event::Kind::up, .at = { p.x + 9, p.y } });
    CHECK(s.actions.empty());
}
TEST("the rules of an offer") {
    using enum Capsule::Action;
    Capsule::Offer offer{ .title = "Google Meet call detected", .app = "Google Meet", .key = "meet.google.com", .page = true };
    CapsuleStage   s(offer);
    CHECK(s.stage.press("More") && s.took(read_rules));
    s.run(1), CHECK(s.stage.find("Always record") && s.stage.find("Don't offer") && !s.stage.find("Record"));
    CHECK(s.stage.press("Cancel") && s.took(leave_rules));
    s.run(1), CHECK(s.stage.find("Record") && !s.stage.find("Cancel"));

    // The name of the meeting arrives, and the capsule goes back to the question.
    CHECK(s.stage.press("More") && s.took(read_rules));
    offer.title = "Design sync", s.show(offer);
    CHECK(s.took(leave_rules) && s.stage.find("Record"));

    offer.always = false, s.show(offer);
    CHECK(s.stage.press("More"));
    s.run(1), CHECK(!s.stage.find("Always record") && s.stage.find("Don't offer"));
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
TEST("a capsule without movement needs no frames") {
    using namespace std::chrono_literals;
    const auto wait = [](CapsuleStage & s) { return s.stage.ui().next_frame(); };
    CapsuleStage offer(Capsule::Offer{ .title = "Zoom call detected", .key = "zoom", .page = true }), recording(Capsule::Recording{ Clock::now() });
    CHECK(!wait(offer) && wait(recording) > 500ms);  // Only the time of the recording changes.
    CHECK(recording.capsule.hear(0.1f));
    recording.run(1);
    CHECK(wait(recording) <= 16ms && !recording.stage.ui().next_area().empty() && !recording.capsule.hear(0.1f));
    CHECK(!recording.capsule.hear(0));
    recording.run(4), CHECK(wait(recording) > 500ms);

    offer.capsule.hide(), offer.run(1);
    CHECK(offer.capsule.gone() && !wait(offer) && offer.stage.ui().nodes().empty());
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
    // The pill stands 12 points from this corner of its screen.
    const auto stands_in = [&](Corner corner) {
        const NSRect   f = panel().frame, screen = NSScreen.screens.firstObject.frame;
        const ui::Rect frame{ float(f.origin.x), float(NSMaxY(screen) - NSMaxY(f)), float(f.size.width), float(f.size.height) }, room = ui::screen_at(frame.center()).visible;
        constexpr auto r = Capsule::kRoom;
        return corner == Corner::top_left ? frame.x + r.left == room.x + 12 && frame.y + r.top == room.y + 12
                                          : frame.right() - r.right == room.right() - 12 && frame.bottom() - r.bottom == room.bottom() - 12;
    };

    FakeMac       mac;
    CapsuleWindow window(mac.settings, mac.calls, mac.meetings);
    CHECK(!panel());
    mac.users.f({ kZoom }), mac.wait(2s);
    if (!CHECK(panel())) return;
    CHECK(!panel().canBecomeKeyWindow && !panel().visible && panel().level >= NSStatusWindowLevel && panel().sharingType == NSWindowSharingNone);
    CHECK(!panel().opaque && !panel().hasShadow && (panel().styleMask & NSWindowStyleMaskNonactivatingPanel));
    CHECK(run_until([&] { return draw(); }) && stands_in(Corner::top_left));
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
    CHECK(mac.shows<Capsule::Offer>() == Capsule::Offer{ "Design sync", "Google Meet", "meet.google.com", true, true });
    CHECK(mac.press(Capsule::Action::record));
    if (!CHECK(mac.meetings.recording())) return;
    const Meeting & m = *mac.meetings.current();
    CHECK(m.title == "Design sync" && m.app == "Google Meet" && m.title_source == TitleSource::call);
    CHECK(!mac.calls.offer() && mac.shows<Capsule::Recording>() == Capsule::Recording{ mac.shows<Capsule::Recording>()->since });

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
    CHECK(policy_of(*mac.settings, kZoom.key) == MeetingPolicy::never_offer);
    mac.users.f({}), mac.wait(61s), mac.users.f({ kZoom, kSlack }), mac.wait(20s);
    CHECK_EQ(mac.shows<Capsule::Offer>().value_or(Capsule::Offer{}).key, kSlack.key);
    CHECK(mac.press(Capsule::Action::always) && mac.meetings.current()->app == "Slack huddles");
    CHECK(policy_of(*mac.settings, kSlack.key) == MeetingPolicy::always_record);
}
TEST("a call with the rule always record needs no question") {
    FakeMac mac([](Settings & s) { s.meetings_policy = MeetingPolicy::always_record, s.meetings_stop_on_end = true; });
    mac.users.f({ kZoom });
    mac.wait(2s);
    CHECK(mac.meetings.recording() && mac.meetings.current()->app == "Zoom");
    mac.users.f({});
    mac.wait(3s);
    const auto end = mac.shows<Capsule::Ended>();
    CHECK(end && end->call == "Zoom" && end->stop_at == mac.now + 30s);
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
TEST("a reminder starts a recording or opens the call") {
    FakeMac mac;
    auto    soon = event("1", mac.wall() + 10 * 60'000, mac.wall() + 40 * 60'000), later = event("2", mac.wall() + 20 * 60'000, mac.wall() + 40 * 60'000);
    soon.url     = "https://zoom.us/j/1";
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
