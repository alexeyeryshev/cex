#include "presence.hpp"

#include "../base/cf.hpp"

#import <AppKit/AppKit.h>
#include <algorithm>
#include <array>

namespace cex {

struct Presence::Impl {
    enum Reason { display_sleeps, mac_sleeps, other_user, locked };

    Presence &            owner;
    std::array<bool, 4>   reasons{};  // Each one ends on its own: a display can wake up while the screen is still locked.
    NSMutableArray * const observers = [NSMutableArray new];

    explicit Impl(Presence & p) : owner(p) {
        // macOS reports only the changes, so this reads the state at the start.
        const Cf<CFDictionaryRef> session(CGSessionCopyCurrentDictionary());
        reasons[display_sleeps] = CGDisplayIsAsleep(CGMainDisplayID());
        reasons[locked]         = [((__bridge NSDictionary *)session.get())[@"CGSSessionScreenIsLocked"] boolValue];

        observe(display_sleeps, NSWorkspaceScreensDidSleepNotification, NSWorkspaceScreensDidWakeNotification);
        observe(mac_sleeps, NSWorkspaceWillSleepNotification, NSWorkspaceDidWakeNotification);
        observe(other_user, NSWorkspaceSessionDidResignActiveNotification, NSWorkspaceSessionDidBecomeActiveNotification);
        observe_lock(CFSTR("com.apple.screenIsLocked"), [](auto, void * self, auto...) { static_cast<Impl *>(self)->set(locked, true); });
        observe_lock(CFSTR("com.apple.screenIsUnlocked"), [](auto, void * self, auto...) { static_cast<Impl *>(self)->set(locked, false); });
    }
    ~Impl() {
        for (id o in observers) [NSWorkspace.sharedWorkspace.notificationCenter removeObserver:o];
        CFNotificationCenterRemoveEveryObserver(CFNotificationCenterGetDistributedCenter(), this);
    }

    [[nodiscard]] bool away() const { return std::ranges::contains(reasons, true); }
    void               set(Reason r, bool on) {
        const bool before = away();
        reasons[r]        = on;
        if (away() != before) owner.changed();
    }
    void observe(Reason r, NSNotificationName begins, NSNotificationName ends) {
        for (const bool on : { true, false })
            [observers addObject:[NSWorkspace.sharedWorkspace.notificationCenter addObserverForName:on ? begins : ends object:nil queue:nil usingBlock:^(NSNotification *) { set(r, on); }]];
    }
    // `NSDistributedNotificationCenter` waits until the app is active. This does not.
    void observe_lock(CFStringRef name, CFNotificationCallback f) {
        CFNotificationCenterAddObserver(CFNotificationCenterGetDistributedCenter(), this, f, name, nullptr, CFNotificationSuspensionBehaviorDeliverImmediately);
    }
};

Presence::Presence() : impl_(std::make_unique<Impl>(*this)) {}
Presence::~Presence() = default;
bool Presence::away() const { return impl_->away(); }

}  // namespace cex
