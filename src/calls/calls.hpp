// Watches for calls, offers to record them, and decides what the capsule shows. Main thread only.
//
//     Calls         calls(settings, meetings, { .calendar_allowed = [&] { return permissions.granted(Permission::calendar); } });
//     CapsuleWindow capsule(settings, calls, meetings);
//     auto a = permissions.changed.connect([&](Permission) { calls.update(); });
//     auto b = calls.opened.connect([&](const std::string & id) { show_meeting(id); });
//     if (const auto id = calls.record(); !id) show(id.error().message);              // The button of the page, and the menu.
//
// While the setting is off and no meeting runs, nothing here runs: no listener, no timer, and no window.
#pragma once
#include "../meetings/meetings.hpp"
#include "../system/apps.hpp"
#include "calendar.hpp"
#include "capsule.hpp"
#include "detector.hpp"
#include "huddle.hpp"
#include "watch.hpp"

namespace cex {

// What `Calls` needs from the Mac. A test gives other functions.
struct CallHost {
    Fn<Subscription(Fn<void(std::vector<Call>)>)>                microphone_users = watch_microphone_users;
    Fn<void(const std::string & browser, Fn<void(Page)> done)>   read_page        = browser_reader();
    Fn<Subscription(Fn<void(const CallLook &)>)>                 huddle           = watch_huddle;
    Fn<Subscription(Fn<void(std::vector<CalendarEvent>)>)>       calendar         = watch_calendar;
    Fn<bool()>                                                   calendar_allowed = [] { return false; };
    Fn<void(const std::string &)>                                open_url         = cex::open_url;
    Fn<Clock::time_point()>                                      now              = Clock::now;
    Fn<int64_t()>                                                now_ms           = cex::now_ms;
};

class Calls : NoCopy {
  public:
    using Time = Clock::time_point;
    Calls(SettingsStore & settings, Meetings & meetings, CallHost host);

    void update();  // Call this after a change of the permission for the calendar.

    Result<std::string> record();                            // Without a call. The title comes from the calendar. Returns the id.
    Result<>            act(Capsule::Action action);         // A button of the capsule. The page has some of them too.
    void                copy_text(const Meeting & m) const;  // The document with the transcript. The meeting can still run.

    [[nodiscard]] std::optional<Capsule::Content> capsule() const;  // Empty: no capsule.
    [[nodiscard]] const Call *                    offer() const { return detector_.offer(); }
    [[nodiscard]] std::vector<CalendarEvent>      upcoming() const { return upcoming_events(events_, host_.now_ms()); }  // For the menu.
    [[nodiscard]] std::optional<Time>             next_step() const { return next_; }                                   // Of the timer.

    Signal<>                    changed;
    Signal<const std::string &> opened;  // The user wants to see this meeting.

  private:
    // The page of a browser that uses the microphone.
    struct Tab {
        Page page;
        Time next;  // The next look at it.
        bool reading = false;
    };
    void                step();
    void                read_pages(Time now);
    std::vector<Call>   calls() const;
    Result<std::string> start(Call call);

    SettingsStore &              settings_;
    Meetings &                   meetings_;
    CallHost                     host_;
    CallDetector                 detector_;
    std::vector<Call>            users_;  // Of the microphone.
    std::map<std::string, Tab>   tabs_;   // For each browser of them.
    std::vector<CalendarEvent>   events_;
    std::vector<std::string>     dismissed_;
    std::optional<CalendarEvent> reminder_;
    std::optional<Meeting>       saved_;
    std::optional<Call>          call_;  // The recording belongs to it.
    Time                         since_;
    bool                         recording_ = false, calendar_allowed_ = false;
    std::optional<Time>          next_;
    Timer                        timer_;
    std::optional<Subscription>  users_watch_, calendar_watch_, huddle_watch_;
    std::array<Subscription, 3>  connections_;
    Alive                        alive_;
};

}  // namespace cex
