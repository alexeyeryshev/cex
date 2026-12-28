#include "system_audio.hpp"

#include "../base/apple.h"
#include "../base/async.hpp"
#include "../base/log.hpp"
#include "blocks.hpp"
#include "devices.hpp"
#include "hal.hpp"

#import <CoreAudio/AudioHardwareTapping.h>
#import <CoreAudio/CATapDescription.h>
#include <unistd.h>

namespace cex {
namespace {

// A tap hears the output of processes. Only an audio device can read it, so Cex makes a private device for it.
struct Tap : NoCopy {
    AudioObjectID                 tap = kAudioObjectUnknown, device = kAudioObjectUnknown;
    std::shared_ptr<hal::Capture> capture;
    ~Tap() {
        capture.reset();
        if (device != kAudioObjectUnknown) AudioHardwareDestroyAggregateDevice(device);
        if (tap != kAudioObjectUnknown) AudioHardwareDestroyProcessTap(tap);
    }
};

// Cex itself, its other programs, and processes that macOS does not describe.
NSArray<NSNumber *> * excluded_processes() {
    NSMutableArray * out = [NSMutableArray array];
    const auto       own = str(NSBundle.mainBundle.bundleIdentifier);
    for (const auto id : hal::list<AudioObjectID>(kAudioObjectSystemObject, hal::property(kAudioHardwarePropertyProcessObjectList))) {
        const auto pid    = hal::get<pid_t>(id, hal::property(kAudioProcessPropertyPID));
        const auto bundle = hal::get<CFStringRef>(id, hal::property(kAudioProcessPropertyBundleID));
        const auto name   = bundle ? str((__bridge_transfer NSString *) *bundle) : std::string();
        if (!pid || *pid == ::getpid() || !bundle || (!own.empty() && name == own)) [out addObject:@(id)];
    }
    return out;
}

Result<std::shared_ptr<Tap>> make_tap(Fn<void()> ready) {
    @autoreleasepool {
        CATapDescription * what = [[CATapDescription alloc] initStereoGlobalTapButExcludeProcesses:excluded_processes()];
        what.name               = @"Cex Meeting System Audio";
        what.privateTap         = YES;
        what.muteBehavior       = CATapUnmuted;
        if (@available(macOS 26.0, *))
            if (NSString * own = NSBundle.mainBundle.bundleIdentifier) what.bundleIDs = @[ own ];
        const auto t = std::make_shared<Tap>();
        if (const auto s = AudioHardwareCreateProcessTap(what, &t->tap)) return fail("cannot record the system audio (status {})", s);
        const auto     format = hal::get<AudioStreamBasicDescription>(t->tap, hal::property(kAudioTapPropertyFormat));
        NSDictionary * device = @{
            @kAudioAggregateDeviceNameKey : @"Cex Meeting Audio",
            @kAudioAggregateDeviceUIDKey : ns(std::format("{}meeting.{}", kOwnDevice, str(NSUUID.UUID.UUIDString))),
            @kAudioAggregateDeviceIsPrivateKey : @YES,
            @kAudioAggregateDeviceTapAutoStartKey : @YES,
            @kAudioAggregateDeviceTapListKey : @[ @{ @kAudioSubTapUIDKey : what.UUID.UUIDString, @kAudioSubTapDriftCompensationKey : @YES } ],
        };
        if (const auto s = AudioHardwareCreateAggregateDevice((__bridge CFDictionaryRef) device, &t->device)) return fail("cannot record the system audio (status {})", s);
        auto capture = hal::Capture::start(t->device, format.value_or(AudioStreamBasicDescription{}), std::move(ready));
        if (!capture) return std::unexpected(capture.error());
        t->capture = std::move(*capture);
        return t;
    }
}

}  // namespace

struct SystemAudio::Impl {
    void start() {
        queue.run([this, w = alive.weak(), id = ++last_id] {
            auto made = make_tap([this, w] { if (!w.expired()) drain(); });
            on_main([this, w, id, made = std::move(made)]() mutable {
                if (w.expired() || id != last_id) return;
                if (made) return use(std::move(*made));
                log("system audio: {}", made.error().message);
                if (++attempts < 4) again = Timer::once(attempts * 500ms, [this] { start(); });
                else if (const auto f = std::exchange(lost, {})) f(made.error().message);
            });
        });
    }
    void use(std::shared_ptr<Tap> t) {
        stop();
        tap      = std::move(t);
        attempts = 0;
        read     = 0;
        blocks.emplace(tap->capture->tape->rate(), gate);
        tap->capture->tape->wake(true);
    }
    void stop() {
        if (tap) queue.run([t = std::exchange(tap, {})] {});
    }
    void drain() {
        if (!tap) return;
        const Tape & tape = *tap->capture->tape;
        const auto   end  = tape.end();
        const auto   from = std::exchange(read, end);
        blocks->add(tape.read(from, end), block);
    }

    Fn<void(const AudioBlock &)>        block;
    Fn<void(const std::string &)>       lost;
    std::shared_ptr<Tap>                tap;
    uint64_t                            read = 0, last_id = 0;
    int                                 attempts = 0;
    VoiceGate                           gate;
    std::optional<BlockMaker>           blocks;
    Timer                               again;
    Alive                               alive;
    // A tap stops when the output device changes. The changes come in groups, so wait for the last one.
    hal::Watch                          output{ kAudioObjectSystemObject, kAudioHardwarePropertyDefaultOutputDevice, [this] { again = Timer::once(300ms, [this] { start(); }); } };
    hal::Watch                          service{ kAudioObjectSystemObject, kAudioHardwarePropertyServiceRestarted, [this] { again = Timer::once(300ms, [this] { start(); }); } };
    SerialQueue                         queue{ "local.cex.system-audio", Qos::interactive };
};

SystemAudio::SystemAudio() : impl_(std::make_unique<Impl>()) {}
SystemAudio::~SystemAudio() { impl_->stop(); }

Result<std::unique_ptr<SystemAudio>> SystemAudio::listen(Fn<void(const AudioBlock &)> block, Fn<void(const std::string & reason)> lost) {
    std::unique_ptr<SystemAudio> audio(new SystemAudio);
    audio->impl_->block = std::move(block);
    audio->impl_->lost  = std::move(lost);
    audio->impl_->start();
    return audio;
}

}  // namespace cex
