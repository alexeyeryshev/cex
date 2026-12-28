// Reads the windows of another app with the Accessibility functions of macOS. Objective-C++ files only, not on the main
// thread: each question is a message to the other app, and that app can be slow. An element is an `id` for ARC.
#pragma once
#include "../base/apple.h"
#include "../base/clock.hpp"

#import <AppKit/AppKit.h>
#import <ApplicationServices/ApplicationServices.h>
#include <algorithm>
#include <vector>

namespace cex::ax {

inline AXUIElementRef ref(id element) { return (__bridge AXUIElementRef) element; }
inline bool           is_element(id v) { return v && CFGetTypeID((__bridge CFTypeRef) v) == AXUIElementGetTypeID(); }
template <class T> T * as(id v) { return [v isKindOfClass:[T class]] ? v : nil; }

inline id get(id element, NSString * attribute) {
    CFTypeRef value = nullptr;
    return AXUIElementCopyAttributeValue(ref(element), (__bridge CFStringRef) attribute, &value) == kAXErrorSuccess ? CFBridgingRelease(value) : nil;
}

// The limits for all questions of one look.
struct Budget {
    float             answer = 0.02f;  // Seconds for one answer.
    size_t            elements = 0;
    Clock::time_point end;
    bool              over = false;
    bool              spend() {
        over = over || !elements || Clock::now() >= end;
        elements -= !over;
        return !over;
    }
};

// Reads several attributes with one message. Nil after an error. A missing attribute is an object of another class.
inline NSArray * get(id element, NSArray<NSString *> * attributes, Budget & budget) {
    if (!is_element(element) || !budget.spend()) return nil;
    AXUIElementSetMessagingTimeout(ref(element), budget.answer);
    CFArrayRef values = nullptr;
    if (AXUIElementCopyMultipleAttributeValues(ref(element), (__bridge CFArrayRef) attributes, AXCopyMultipleAttributeOptions(), &values) != kAXErrorSuccess) return nil;
    NSArray * const out = CFBridgingRelease(values);
    return out.count == attributes.count ? out : nil;
}
// Goes through a tree from the top, level by level. The last attribute is the children. `visit(element, values)` returns
// true to see the children of an element.
template <class F> void walk(id root, NSArray<NSString *> * attributes, Budget & budget, F && visit) {
    std::vector<id> next{ root };
    for (size_t i = 0; i < next.size() && !budget.over; ++i) {
        const id        element = std::exchange(next[i], nil);
        NSArray * const values  = get(element, attributes, budget);
        if (!values || !visit(element, values)) continue;
        for (id child in as<NSArray>(values.lastObject)) {
            if (next.size() - i > budget.elements) break;
            next.push_back(child);
        }
    }
}

// The focused window, the main window, and the other ones.
inline std::vector<id> windows(id app) {
    std::vector<id> out;
    const auto      add = [&](id window) {
        if (is_element(window) && std::ranges::none_of(out, [&](id w) { return [w isEqual:window]; })) out.push_back(window);
    };
    add(get(app, NSAccessibilityFocusedWindowAttribute));
    add(get(app, NSAccessibilityMainWindowAttribute));
    for (id window in as<NSArray>(get(app, NSAccessibilityWindowsAttribute))) add(window);
    return out;
}

// Apps with web content build their tree only after this message.
inline void want_web_content(id app) { AXUIElementSetAttributeValue(ref(app), CFSTR("AXManualAccessibility"), kCFBooleanTrue); }

}  // namespace cex::ax
