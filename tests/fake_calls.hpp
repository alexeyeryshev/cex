// A Mac with calls and meetings, but without its sound, its apps, and its calendar. The clock moves only when a test says so.
//
//     FakeMac mac;
//     mac.users.f({ kZoom });                       // Zoom uses the microphone.
//     mac.wait(2s);
//     CHECK(mac.press(Capsule::Action::record));
//     mac.finish();                                 // Somebody speaks, and the recording ends.
#pragma once
#include "calls/calls.hpp"
#include "check.hpp"

#include <map>
#include <stdlib.h>

namespace cex {

// Somebody who listens to the fake Mac, or nobody.
template <class T> struct Listener {
    Fn<void(T)> f;
    Subscription connect(Fn<void(T)> g) {
        f = std::move(g);
        return Subscription(std::shared_ptr<void>(nullptr, [this](void *) { f = nullptr; }));
    }
    explicit operator bool() const { return static_cast<bool>(f); }
};

struct FakeMac {
    const TempFolder                            home;
    const std::string                           clipboard = std::format("cex-test-calls-{}", ::getpid());
    const bool                                  private_  = ::setenv("CEX_HOME", home.path.c_str(), 1) == 0 && ::setenv("CEX_CLIPBOARD", clipboard.c_str(), 1) == 0;
    Clock::time_point                           now{ 1h };
    const int64_t                               start_ms = cex::now_ms();
    Listener<std::vector<Call>>                 users;
    Listener<std::vector<CalendarEvent>>        calendar;
    Listener<const CallLook &>                  huddle;
    std::map<std::string, Page>                 pages;
    std::vector<Clock::time_point>              reads;  // Of pages.
    std::vector<std::string>                    urls, opened;
    bool                                        allowed = true, microphone = true;  // The permission for the calendar, and the sound.
    bool                                        hears   = true;                     // The permission for the sound of other apps.
    bool                                        slow    = false;                    // The speech model does not answer.
    std::array<Fn<void(const AudioBlock &)>, 2> sound;

    SettingsStore settings{ home / "settings.json" };
    Meetings      meetings{ settings, {
        .listen = [this](MeetingTrack t, Fn<void(const AudioBlock &)> block, auto) -> Result<std::shared_ptr<void>> {
            sound[std::to_underlying(t)] = std::move(block);
            return microphone ? Result<std::shared_ptr<void>>(std::make_shared<int>()) : fail("no sound");
        },
        .transcribe = [this](Pcm, std::stop_token) -> Task<Result<std::string>> {
            while (slow) co_await sleep(1ms);
            co_return "hello there";
        },
        .trash      = [](const std::string & path) { return remove_tree(path); },
    } };
    Calls calls{ settings, meetings, {
        .microphone_users = [this](auto f) { return users.connect(std::move(f)); },
        .read_page        = [this](const std::string & browser, auto done) { reads.push_back(now), done(pages[browser]); },
        .huddle           = [this](auto f) { return huddle.connect(std::move(f)); },
        .calendar         = [this](auto f) { return calendar.connect(std::move(f)); },
        .calendar_allowed = [this] { return allowed; },
        .sound_allowed    = [this] { return hears; },
        .open_url         = [this](const std::string & url) { urls.push_back(url); },
        .now              = [this] { return now; },
        .now_ms           = [this] { return wall(); },
    } };
    Subscription open = calls.opened.connect([this](const std::string & id) { opened.push_back(id); });

    explicit FakeMac(Fn<void(Settings &)> change = [](Settings &) {}) {
        set([&](Settings & s) { s.meetings_enabled = true, change(s); });
    }
    void                  set(Fn<void(Settings &)> change) { CHECK(settings.update(std::move(change))); }
    int64_t               wall() const { return start_ms + std::chrono::duration_cast<std::chrono::milliseconds>(now - Clock::time_point{ 1h }).count(); }
    bool                  press(Capsule::Action a) { return calls.act(a).has_value(); }
    void                  wait(Clock::duration time) {
        const auto end = now + time;
        for (int steps = 0; calls.next_step() && *calls.next_step() <= end && CHECK(++steps < 1000);) now = std::max(now, *calls.next_step()), calls.update();
        now = end;
    }
    // What the capsule shows, if it is a `T`.
    template <class T> std::optional<T> shows() const {
        const auto c = calls.capsule();
        return c && std::holds_alternative<T>(*c) ? std::optional(std::get<T>(*c)) : std::nullopt;
    }
    // Somebody speaks for a second on both sides.
    void speak() {
        std::vector<float> voice(320);
        for (int i = 0; i < 50; ++i)
            for (const auto & f : sound) {
                for (float & v : voice) v = uniform(-0.3f, 0.3f);
                f({ .pcm = voice, .peak = 0.3f, .rms = 0.17f, .speech = true });
            }
    }
    // Somebody speaks, the recording ends, and the transcript is ready.
    void finish() {
        speak();
        CHECK(meetings.stop());
        CHECK(run_until([&] { return !meetings.current() && !meetings.list().empty() && !meetings.list()[0].in_progress; }));
    }
};

}  // namespace cex
