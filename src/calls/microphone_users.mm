#include "../audio/hal.hpp"
#include "../base/apple.h"
#include "../base/async.hpp"
#include "watch.hpp"

#import <AppKit/AppKit.h>
#include <algorithm>

namespace cex {
namespace {

using Changed = Fn<void(std::vector<Call>)>;

// CoreAudio does not know the bundle id of each process.
std::string bundle_of(AudioObjectID process) {
    if (auto id = hal::text(process, kAudioProcessPropertyBundleID); !id.empty()) return id;
    const auto pid = hal::get<pid_t>(process, hal::property(kAudioProcessPropertyPID));
    return pid ? str([NSRunningApplication runningApplicationWithProcessIdentifier:*pid].bundleIdentifier) : std::string();
}

// Lives on its queue, because a question to CoreAudio can take a long time while the audio system is busy.
struct Users : std::enable_shared_from_this<Users>, NoCopy {
    struct Process {
        AudioObjectID                    object;
        std::string                      bundle;  // Empty if this is no call app.
        AudioObjectPropertyListenerBlock block = nil;
    };
    const dispatch_queue_t           queue = dispatch_queue_create("cex.microphone-users", dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL, QOS_CLASS_UTILITY, 0));
    const std::weak_ptr<Changed>     changed;
    std::vector<Process>             processes;
    std::vector<Call>                calls;
    AudioObjectPropertyListenerBlock on_list = nil, on_restart = nil;

    explicit Users(const std::shared_ptr<Changed> & f) : changed(f) {}

    AudioObjectPropertyListenerBlock listen(AudioObjectID object, AudioObjectPropertySelector what, void (Users::*f)()) {
        const AudioObjectPropertyListenerBlock block = [weak = weak_from_this(), f](UInt32, const AudioObjectPropertyAddress *) {
            if (const auto self = weak.lock()) (*self.*f)();
        };
        const auto address = hal::property(what);
        AudioObjectAddPropertyListenerBlock(object, &address, queue, block);
        return block;
    }
    void ignore(AudioObjectID object, AudioObjectPropertySelector what, AudioObjectPropertyListenerBlock block) {
        const auto address = hal::property(what);
        if (block) AudioObjectRemovePropertyListenerBlock(object, &address, queue, block);
    }

    void begin() {
        on_list    = listen(kAudioObjectSystemObject, kAudioHardwarePropertyProcessObjectList, &Users::look);
        on_restart = listen(kAudioObjectSystemObject, kAudioHardwarePropertyServiceRestarted, &Users::again);
        look();
    }
    void end() {
        ignore(kAudioObjectSystemObject, kAudioHardwarePropertyProcessObjectList, on_list);
        ignore(kAudioObjectSystemObject, kAudioHardwarePropertyServiceRestarted, on_restart);
        for (const Process & p : processes) ignore(p.object, kAudioProcessPropertyIsRunningInput, p.block);
    }
    // The audio system restarted. It has new objects, and it forgot the listeners.
    void again() { end(), processes.clear(), begin(); }
    void look() {
        const auto objects = hal::list<AudioObjectID>(kAudioObjectSystemObject, hal::property(kAudioHardwarePropertyProcessObjectList));
        std::erase_if(processes, [&](const Process & p) { return !std::ranges::contains(objects, p.object); });
        for (const AudioObjectID object : objects) {
            if (std::ranges::contains(processes, object, &Process::object)) continue;
            std::string bundle = bundle_of(object);
            Process     p{ object, call_of_app(bundle) ? std::move(bundle) : std::string() };
            if (!p.bundle.empty()) p.block = listen(object, kAudioProcessPropertyIsRunningInput, &Users::tell);
            processes.push_back(std::move(p));
        }
        tell();
    }
    void tell() {
        std::vector<std::string> active;
        for (const Process & p : processes)
            if (!p.bundle.empty() && hal::get<UInt32>(p.object, hal::property(kAudioProcessPropertyIsRunningInput)).value_or(0)) active.push_back(p.bundle);
        auto now = call_apps(active);
        if (now == calls) return;
        calls = now;
        on_main([f = changed, now = std::move(now)]() mutable {
            if (const auto here = f.lock()) (*here)(std::move(now));
        });
    }
};

struct Handle : NoCopy {
    std::shared_ptr<Changed> changed;
    std::shared_ptr<Users>   users = std::make_shared<Users>(changed);
    explicit Handle(Changed f) : changed(std::make_shared<Changed>(std::move(f))) {
        dispatch_async(users->queue, [u = users] { u->begin(); });
    }
    ~Handle() {
        dispatch_async(users->queue, [u = users] { u->end(); });
    }
};

}  // namespace

Subscription watch_microphone_users(Fn<void(std::vector<Call>)> changed) { return Subscription(std::make_shared<Handle>(std::move(changed))); }

}  // namespace cex
