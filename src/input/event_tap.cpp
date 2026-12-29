#include "event_tap.hpp"

#include "../base/cf.hpp"
#include "../base/log.hpp"

#include <ApplicationServices/ApplicationServices.h>
#include <Carbon/Carbon.h>
#include <IOKit/hidsystem/IOHIDLib.h>
#include <IOKit/hidsystem/IOHIDParameter.h>
#include <future>
#include <mutex>
#include <pthread.h>
#include <thread>

namespace cex {
namespace {

template <CGEventType... types> constexpr CGEventMask kMask = ((1ull << types) | ...);

// Three taps, so that the mouse costs nothing while no dictation runs. The first one gets the keys.
struct Kind {
    CGEventMask events;
    bool (*needed)(const KeyFilter & f);
};
constexpr Kind kKinds[] = {
    { kMask<kCGEventKeyDown, kCGEventKeyUp, kCGEventFlagsChanged>, [](const KeyFilter &) { return true; } },
    { kMask<kCGEventLeftMouseDown, kCGEventLeftMouseUp, kCGEventLeftMouseDragged, kCGEventRightMouseDown, kCGEventRightMouseUp, kCGEventRightMouseDragged>,
      [](const KeyFilter & f) { return f.all; } },
    { kMask<kCGEventOtherMouseDown, kCGEventOtherMouseUp, kCGEventOtherMouseDragged>, [](const KeyFilter & f) { return f.all || f.middle_button; } },
};

}  // namespace

struct EventTap::Impl {
    struct Tap {
        Impl *            owner = nullptr;
        const Kind *      kind  = nullptr;
        Cf<CFMachPortRef> port;
    };
    std::mutex                 mutex;  // Protects the reader.
    KeyReader                  reader;
    std::array<Tap, 3>         taps;
    Access                     access = Access::none;
    std::thread                thread;
    CFRunLoopRef               loop = nullptr;
    Fn<void(const KeyEvent &)> on_event;
    Hotkeys                    hotkeys{ [this](const KeyEvent & e) {  // After the end of Secure Input, the tap gets the key too.
        if (e.kind != KeyEvent::Kind::down || IsSecureEventInputEnabled()) on_event(e);
    } };
    bool                       offered = false;  // Some hotkeys are on. Only the thread of the tap uses this.
    Timer                      soon, look;
    Alive                      alive;

    Impl() {
        const auto center = CFNotificationCenterGetDistributedCenter();
        CFNotificationCenterAddObserver(
            center, this, [](CFNotificationCenterRef, void * self, CFStringRef, const void *, CFDictionaryRef) { static_cast<Impl *>(self)->read_layout(); },
            kTISNotifySelectedKeyboardInputSourceChanged, nullptr, CFNotificationSuspensionBehaviorDeliverImmediately);
        // macOS sends this after each change in the list of the apps with the accessibility permission. The new right is there a moment later.
        CFNotificationCenterAddObserver(
            center, this,
            [](CFNotificationCenterRef, void * self, CFStringRef, const void *, CFDictionaryRef) {
                auto & tap = *static_cast<Impl *>(self);
                if (tap.on_event) tap.soon = Timer::once(300ms, [&tap] { tap.open(); });
            },
            CFSTR("com.apple.accessibility.api"), nullptr, CFNotificationSuspensionBehaviorDeliverImmediately);
    }
    ~Impl() {
        CFNotificationCenterRemoveEveryObserver(CFNotificationCenterGetDistributedCenter(), this);
        close();
    }

    void read_layout() {
        const auto             now = KeyLayout::current();
        const std::scoped_lock lock(mutex);
        reader.layout = now;
    }

    // Follows the permissions. A tap that lost its right must go at once, because each key of the user would wait for it.
    void open() {
        const bool   full = can_press_keys();
        const Access now  = full ? Access::full : CGPreflightListenEventAccess() ? Access::listen : Access::none;
        // macOS does not tell about each new right. The user can give it while the app has no window, and then expects that the shortcut works.
        if (full) look.stop();
        else if (!look) look = Timer(1s, [this] { can_press_keys() ? open() : void(); }, 500ms);
        if (now == access) return;
        close();
        if (now == Access::none) return;
        read_layout();
        reader.can_take = full;
        reader.caps_on  = CGEventSourceFlagsState(kCGEventSourceStateHIDSystemState) & kCGEventFlagMaskAlphaShift;
        reader.unseen   = 0;
        for (size_t i = 0; i < taps.size(); ++i) {
            Tap & tap = taps[i] = { this, &kKinds[i], nullptr };
            // Only the tap for the keys can keep an event. The other two cannot slow down the mouse.
            const auto option = full && i == 0 ? kCGEventTapOptionDefault : kCGEventTapOptionListenOnly;
            tap.port.reset(CGEventTapCreate(kCGSessionEventTap, kCGHeadInsertEventTap, option, tap.kind->events, &on_tap, &tap));
            if (tap.port) CGEventTapEnable(tap.port.get(), tap.kind->needed(reader.filter));
        }
        if (!taps[0].port) return log("macOS refused the event tap"), close();
        std::promise<CFRunLoopRef> ready;
        auto                       running = ready.get_future();
        thread                             = std::thread([this, &ready] {
            pthread_setname_np("cex.keys");
            pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
            for (const auto & tap : taps) {
                if (!tap.port) continue;
                const Cf<CFRunLoopSourceRef> source(CFMachPortCreateRunLoopSource(nullptr, tap.port.get(), 0));
                CFRunLoopAddSource(CFRunLoopGetCurrent(), source.get(), kCFRunLoopCommonModes);
            }
            ready.set_value(CFRunLoopGetCurrent());
            CFRunLoopRun();
        });
        loop   = running.get();
        access = now;
    }
    void close() {
        if (thread.joinable()) {
            // A block runs also if the loop did not start yet. A direct stop would get lost.
            CFRunLoopPerformBlock(loop, kCFRunLoopCommonModes, ^{ CFRunLoopStop(CFRunLoopGetCurrent()); });
            CFRunLoopWakeUp(loop);
            thread.join();
        }
        for (auto & tap : taps)
            if (tap.port) CFMachPortInvalidate(tap.port.get()), tap.port.reset();
        hotkeys.set({}, 0);
        offered = false;
        access  = Access::none;
    }

    // On the thread of the tap.
    static CGEventRef on_tap(CGEventTapProxy, CGEventType type, CGEventRef event, void * context) {
        Tap & tap = *static_cast<Tap *>(context);
        return tap.owner->read(tap, type, event) ? nullptr : event;
    }
    bool read(Tap & tap, CGEventType type, CGEventRef event) {
        const auto now = Clock::now();
        if (type == kCGEventTapDisabledByTimeout || type == kCGEventTapDisabledByUserInput) return enable_again(tap, now), false;
        KeyReader::Answer answer;
        {
            const std::scoped_lock lock(mutex);
            answer = reader.read(type, event, now);
        }
        if (answer.event) send(*answer.event);
        if (type == kCGEventFlagsChanged) offer_hotkeys(mods_from_flags(CGEventGetFlags(event)));
        return answer.taken;
    }
    // While another app uses Secure Input, the tap gets only the modifiers. So a shortcut becomes a hotkey of macOS from the
    // press of its modifiers until their release.
    void offer_hotkeys(Mods held) {
        std::vector<Hotkeys::Key> keys;
        if (IsSecureEventInputEnabled()) {
            const std::scoped_lock lock(mutex);
            keys = reader.next_keys(held);
        }
        if (keys.empty() && !offered) return;
        offered = !keys.empty();
        on_main([this, keys = std::move(keys), held, w = alive.weak()] { w.expired() ? void() : hotkeys.set(keys, held); });
    }
    // macOS stops a tap that is slow, for example while the Mac wakes up. The app then missed some events.
    void enable_again(Tap & tap, Clock::time_point now) {
        // It also stops a tap that has no right anymore.
        if (reader.can_take && !can_press_keys()) return on_main([this, w = alive.weak()] { w.expired() ? void() : open(); });
        std::vector<KeyEvent> missed;
        {
            const std::scoped_lock lock(mutex);
            if (!tap.kind->needed(reader.filter)) return;
            CGEventTapEnable(tap.port.get(), true);
            missed = reader.catch_up(CGEventSourceFlagsState(kCGEventSourceStateHIDSystemState), [](KeyCode k) { return CGEventSourceKeyState(kCGEventSourceStateHIDSystemState, k); }, now);
        }
        for (const auto & e : missed) send(e);
    }
    void send(const KeyEvent & e) {
        on_main([this, e, w = alive.weak()] {
            if (w.expired()) return;
            on_event(e);  // It sets the new filter.
            const std::scoped_lock lock(mutex);
            if (reader.unseen) --reader.unseen;
        });
    }
};

EventTap::EventTap() : impl_(std::make_unique<Impl>()) {}
EventTap::~EventTap() = default;

KeySource::Access EventTap::start(Fn<void(const KeyEvent &)> on_event) {
    impl_->on_event = std::move(on_event);
    impl_->open();
    return impl_->access;
}
void EventTap::set_filter(const KeyFilter & f) {
    std::array<bool, 3> before;
    {
        const std::scoped_lock lock(impl_->mutex);
        if (impl_->reader.filter == f) return;
        std::ranges::transform(kKinds, before.begin(), [&](const Kind & k) { return k.needed(impl_->reader.filter); });
        impl_->reader.filter = f;
    }
    for (size_t i = 0; i < before.size(); ++i)
        if (const bool now = kKinds[i].needed(f); now != before[i] && impl_->taps[i].port) CGEventTapEnable(impl_->taps[i].port.get(), now);
}
uint64_t EventTap::activity() const {
    uint64_t clicks = 0;
    for (const auto type : { kCGEventLeftMouseDown, kCGEventRightMouseDown, kCGEventOtherMouseDown }) clicks += CGEventSourceCounterForEventType(kCGEventSourceStateHIDSystemState, type);
    const std::scoped_lock lock(impl_->mutex);
    return clicks + impl_->reader.activity;
}
bool EventTap::all_keys_up() const {
    if (mods_from_flags(CGEventSourceFlagsState(kCGEventSourceStateHIDSystemState))) return false;
    for (KeyCode k = 0; k < 128; ++k)
        if (k != key::caps_lock && CGEventSourceKeyState(kCGEventSourceStateHIDSystemState, k)) return false;
    return true;
}
void EventTap::break_chord(Mods held) { press_key(key::chord_breaker, held); }

bool EventTap::switch_caps_lock_off() {
    const io_service_t service = IOServiceGetMatchingService(kIOMainPortDefault, IOServiceMatching(kIOHIDSystemClass));
    io_connect_t       hid     = IO_OBJECT_NULL;
    const Defer        close([&] { IOObjectRelease(service), IOServiceClose(hid); });
    if (IOServiceOpen(service, mach_task_self(), kIOHIDParamConnectType, &hid) != KERN_SUCCESS) return false;
    if (IOHIDSetModifierLockState(hid, kIOHIDCapsLockState, false) != KERN_SUCCESS) return false;
    const std::scoped_lock lock(impl_->mutex);
    impl_->reader.caps_on = false;
    return true;
}

}  // namespace cex
