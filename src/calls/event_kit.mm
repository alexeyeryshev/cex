#include "../base/apple.h"
#include "../base/async.hpp"
#include "../base/text.hpp"
#include "calendar.hpp"

#import <AppKit/AppKit.h>
#import <EventKit/EventKit.h>

namespace cex {
namespace {

constexpr size_t         kMaxEvents = 256, kLongest = 8192;
constexpr NSTimeInterval kBefore = 3600, kAhead = 36 * 3600;  // Each new day reads again, so twelve hours are always there.

std::string text(NSString * s) { return one_line(str(s), 500); }

// Other people write these texts, so they can have any length.
NSString * start_of(NSString * s) { return s.length > kLongest ? [s substringToIndex:[s rangeOfComposedCharacterSequenceAtIndex:kLongest].location] : s; }

// Many calendars put the address of the call only into the notes.
std::string link_in_notes(NSString * notes) {
    NSString * const s     = start_of(notes);
    const NSRange    start = [s rangeOfString:@"https://" options:NSCaseInsensitiveSearch];
    if (!s || start.location == NSNotFound) return {};
    NSString * const rest = [s substringFromIndex:start.location];
    const NSRange    end  = [rest rangeOfCharacterFromSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
    return str(end.location == NSNotFound ? rest : [rest substringToIndex:end.location]);
}

CalendarEvent convert(EKEvent * e) {
    CalendarEvent out{
        .id        = str(e.eventIdentifier ?: e.calendarItemIdentifier),
        .title     = text(e.title),
        .url       = e.URL ? str(start_of(e.URL.absoluteString)) : link_in_notes(e.notes),
        .location  = str(start_of(e.location)),
        .start_ms  = std::llround(e.startDate.timeIntervalSince1970 * 1000),
        .end_ms    = std::llround(e.endDate.timeIntervalSince1970 * 1000),
        .all_day   = static_cast<bool>(e.allDay),
        .free      = e.availability == EKEventAvailabilityFree,
        .cancelled = e.status == EKEventStatusCanceled,
    };
    for (EKParticipant * p in e.attendees) out.declined |= p.currentUser && p.participantStatus == EKParticipantStatusDeclined;
    return out;
}

struct CalendarWatch : std::enable_shared_from_this<CalendarWatch>, NoCopy {
    Fn<void(std::vector<CalendarEvent>)> changed;
    EKEventStore *                       store = [EKEventStore new];
    std::vector<std::pair<NSNotificationCenter *, id>> observers;
    bool                                 reading = false, again = false;
    SerialQueue                          queue{ "cex.calendar", Qos::utility };  // The last member, so its work ends first.

    explicit CalendarWatch(Fn<void(std::vector<CalendarEvent>)> f) : changed(std::move(f)) {}
    ~CalendarWatch() {
        for (const auto & [center, observer] : observers) [center removeObserver:observer];
    }
    void begin() {
        const auto on = [&](NSNotificationCenter * center, NSString * name, id object) {
            observers.emplace_back(center, [center addObserverForName:name object:object queue:NSOperationQueue.mainQueue usingBlock:[weak = weak_from_this()](NSNotification *) {
                if (const auto self = weak.lock()) self->read();
            }]);
        };
        on(NSNotificationCenter.defaultCenter, EKEventStoreChangedNotification, store);
        on(NSNotificationCenter.defaultCenter, NSCalendarDayChangedNotification, nil);
        on(NSWorkspace.sharedWorkspace.notificationCenter, NSWorkspaceDidWakeNotification, nil);  // The timer of a reminder stops while the Mac sleeps.
        read();
    }
    void read() {
        if (std::exchange(reading, true)) return void(again = true);
        queue.run([this, weak = weak_from_this()] {
            std::vector<CalendarEvent> events;
            @autoreleasepool {
                NSDate * const from = [NSDate dateWithTimeIntervalSinceNow:-kBefore], * const to = [NSDate dateWithTimeIntervalSinceNow:kAhead];
                for (EKEvent * e in [store eventsMatchingPredicate:[store predicateForEventsWithStartDate:from endDate:to calendars:nil]]) {
                    if (events.size() == kMaxEvents) break;
                    events.push_back(convert(e));
                }
            }
            on_main([weak, events = std::move(events)]() mutable {
                const auto self = weak.lock();
                if (!self) return;
                self->reading = false;
                if (std::exchange(self->again, false)) return self->read();
                self->changed(std::move(events));
            });
        });
    }
};

}  // namespace

Subscription watch_calendar(Fn<void(std::vector<CalendarEvent>)> changed) {
    const auto watch = std::make_shared<CalendarWatch>(std::move(changed));
    watch->begin();
    return Subscription(watch);
}

}  // namespace cex
