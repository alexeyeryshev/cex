#include "permissions.hpp"

#include "../base/apple.h"
#include "../input/keyboard.hpp"
#include "apps.hpp"

#include <dlfcn.h>
#import <AVFoundation/AVFoundation.h>
#import <AppKit/AppKit.h>
#import <EventKit/EventKit.h>

namespace cex {
namespace {

// The names of macOS, in the order of `Permission`: the page of the System Settings, and the service for `tccutil`.
constexpr struct {
    const char *page, *service;
} kPages[] = { { "Microphone", "Microphone" },       { "Accessibility", "Accessibility" }, { "ListenEvent", "ListenEvent" },
               { "ScreenCapture", "ScreenCapture" }, { "ScreenCapture", "AudioCapture" },  { "Calendars", "Calendar" } };

Access if_granted(bool granted) { return granted ? Access::granted : Access::unknown; }

// macOS has no public function for the permission of system audio.
template <class F> F * tcc(const char * name) {
    return reinterpret_cast<F *>(dlsym(dlopen("/System/Library/PrivateFrameworks/TCC.framework/Versions/A/TCC", RTLD_LAZY), name));
}
const CFStringRef kSystemAudio = CFSTR("kTCCServiceAudioCapture");

}  // namespace

Access ask_macos(Permission p) {
    switch (p) {
        case Permission::microphone:
            switch ([AVCaptureDevice authorizationStatusForMediaType:AVMediaTypeAudio]) {
                case AVAuthorizationStatusAuthorized: return Access::granted;
                case AVAuthorizationStatusNotDetermined: return Access::unknown;
                default: return Access::denied;
            }
        case Permission::accessibility: return if_granted(can_press_keys());
        case Permission::input_monitoring: return if_granted(can_press_keys() || CGPreflightListenEventAccess());
        case Permission::screen_recording: return if_granted(CGPreflightScreenCaptureAccess());
        case Permission::system_audio: {
            const auto preflight = tcc<int(CFStringRef, CFDictionaryRef)>("TCCAccessPreflight");
            const int  answer    = preflight ? preflight(kSystemAudio, nullptr) : 2;
            return answer == 0 ? Access::granted : answer == 1 ? Access::denied : Access::unknown;
        }
        case Permission::calendar:
            switch ([EKEventStore authorizationStatusForEntityType:EKEntityTypeEvent]) {
                case EKAuthorizationStatusFullAccess: return Access::granted;
                case EKAuthorizationStatusNotDetermined: return Access::unknown;
                default: return Access::denied;
            }
    }
}

ControlList ControlList::of_macos() {
    if (__builtin_available(macOS 27.3, *)) return { "System & App Protection Override", true };
    if (__builtin_available(macOS 27.0, *)) return { "Device Control and Data Access" };
    return {};
}

namespace {
// The question for the right to control all apps.
void ask_for_control() {
    NSMutableDictionary * const question = [@{ (__bridge NSString *) kAXTrustedCheckOptionPrompt : @YES } mutableCopy];
    if (__builtin_available(macOS 27.3, *)) {
        question[(__bridge NSString *) kAXTrustedCheckOptionTargetBundleIdentifier] = (__bridge NSString *) kAXTrustedCheckTargetAllApplications;
        CGRequestPostEventAccess();  // Only this puts the app under "Recently Requested" in the menu of "+".
    }
    AXIsProcessTrustedWithOptions((__bridge CFDictionaryRef) question);
}

// Makes a function for any thread that runs `f` on the main thread, if the object still lives.
auto later(Alive::Weak alive, auto f) {
    return [alive, f] {
        on_main([alive, f] {
            if (!alive.expired()) f();
        });
    };
}

}  // namespace

Access Permissions::operator[](Permission p) const {
    auto & last = last_[size_t(p)];
    // The answer for accessibility costs nothing, and the user can take this permission away at any time.
    if (!last || p == Permission::accessibility || (last != Access::granted && watch_.expired())) last = ask_macos(p);
    return *last;
}

void Permissions::request(Permission p) {
    const auto done = later(alive_.weak(), [this, p] {
        last_[size_t(p)] = ask_macos(p);
        changed(p);
    });
    if ((*this)[p] == Access::unknown) switch (p) {
            case Permission::microphone: return [AVCaptureDevice requestAccessForMediaType:AVMediaTypeAudio completionHandler:^(BOOL) { done(); }];
            case Permission::calendar: {
                EKEventStore * store = [EKEventStore new];
                return [store requestFullAccessToEventsWithCompletion:^(BOOL, NSError *) {
                    (void) store;  // The question ends if the store goes away.
                    done();
                }];
            }
            case Permission::system_audio:
                if (const auto ask_user = tcc<void(CFStringRef, CFDictionaryRef, void (^)(BOOL))>("TCCAccessRequest")) return ask_user(kSystemAudio, nullptr, ^(BOOL) { done(); });
                break;
            // These add the app to the list on the page, so the user only turns on a switch.
            case Permission::accessibility: ask_for_control(); break;
            case Permission::input_monitoring: CGRequestListenEventAccess(); break;
            case Permission::screen_recording: CGRequestScreenCaptureAccess(); break;
        }
    open_settings(p);
}

void Permissions::request_again(Permission p) {
    const auto then = later(alive_.weak(), [this, p] { request(p); });
    [NSTask launchedTaskWithExecutableURL:ns_url("/usr/bin/tccutil") arguments:@[ @"reset", ns(kPages[size_t(p)].service), ns(bundle_id()) ] error:nil terminationHandler:^(NSTask *) { then(); }];
}

void Permissions::open_settings(Permission p) {
    [NSWorkspace.sharedWorkspace openURL:[NSURL URLWithString:ns(std::format("x-apple.systempreferences:com.apple.preference.security?Privacy_{}", kPages[size_t(p)].page))]];
}

std::shared_ptr<void> Permissions::watch() {
    if (auto same = watch_.lock()) return same;
    start(look());
    timer_ = Timer(1s, [this] { start(look()); }, 200ms);
    const std::shared_ptr<void> token(this, [this, alive = alive_.weak()](void *) {
        if (!alive.expired()) timer_.stop();
    });
    watch_ = token;
    return token;
}

Task<> Permissions::look() {
    const auto alive = alive_.weak();
    auto       now   = last_;
    co_await background();
    for (size_t i = 0; i < now.size(); ++i)
        if (now[i]) now[i] = ask_macos(Permission(i));
    co_await main_thread();
    if (alive.expired()) co_return;
    for (size_t i = 0; i < now.size(); ++i)
        if (now[i] && std::exchange(last_[i], now[i]) != now[i]) changed(Permission(i));
}

}  // namespace cex
