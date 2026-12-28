#include "watch.hpp"

#import <AppKit/AppKit.h>

#include "../base/apple.h"
#include "../ui/window.hpp"

namespace cex::annotate {

Mods         held_modifiers() { return mods_from_flags(CGEventSourceFlagsState(kCGEventSourceStateCombinedSessionState)); }
Subscription watch_user(Fn<bool(const ui::Event &)> f) {
    constexpr NSEventMask kMask = NSEventMaskKeyDown | NSEventMaskFlagsChanged | NSEventMaskMouseMoved | NSEventMaskLeftMouseDragged |
                                  NSEventMaskLeftMouseDown | NSEventMaskLeftMouseUp | NSEventMaskRightMouseDown;
    const auto shared = std::make_shared<Fn<bool(const ui::Event &)>>(std::move(f));
    const auto tell   = [shared](NSEvent * e) {
        using enum ui::Event::Kind;
        const auto keep = shared;  // `f` can end the subscription.
        ui::Event  out{ .kind = move, .at = ui::screen_pointer(), .mods = held_modifiers() };
        switch (e.type) {
            case NSEventTypeKeyDown: out.kind = ui::Event::Kind::key, out.key = e.keyCode, out.repeat = e.isARepeat; break;
            case NSEventTypeFlagsChanged: out.kind = modifiers; break;
            case NSEventTypeLeftMouseDown: out.kind = down; break;
            case NSEventTypeLeftMouseUp: out.kind = up; break;
            case NSEventTypeRightMouseDown: out.kind = right_down; break;
            default: break;
        }
        return (*keep)(out);
    };
    const id ours   = [NSEvent addLocalMonitorForEventsMatchingMask:kMask handler:^NSEvent *(NSEvent * e) { return tell(e) ? nil : e; }];
    const id others = [NSEvent addGlobalMonitorForEventsMatchingMask:kMask handler:^(NSEvent * e) { tell(e); }];
    return Subscription(std::shared_ptr<void>(nullptr, [ours, others](void *) {
        if (ours) [NSEvent removeMonitor:ours];
        if (others) [NSEvent removeMonitor:others];
    }));
}

std::vector<router::WindowInfo> windows_on_screen() {
    std::vector<router::WindowInfo> out;
    NSArray<NSDictionary *> * const list = CFBridgingRelease(CGWindowListCopyWindowInfo(kCGWindowListOptionOnScreenOnly | kCGWindowListExcludeDesktopElements, kCGNullWindowID));
    for (NSDictionary * w in list) {
        const auto number = [&](CFStringRef key) { return [w[(__bridge NSString *)key] intValue]; };
        NSString * const owner = w[(__bridge NSString *)kCGWindowOwnerName], * const title = w[(__bridge NSString *)kCGWindowName];
        CGRect           frame;
        if (number(kCGWindowOwnerPID) == getpid() || number(kCGWindowLayer) != 0) continue;
        if (CGRectMakeWithDictionaryRepresentation((__bridge CFDictionaryRef)w[(__bridge NSString *)kCGWindowBounds], &frame))
            out.push_back({ str(owner), str(title), static_cast<int>(frame.size.width), static_cast<int>(frame.size.height) });
    }
    return out;
}

}  // namespace cex::annotate
