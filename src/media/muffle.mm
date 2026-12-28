#include "muffle.hpp"

#include "../audio/devices.hpp"
#include "../audio/hal.hpp"
#include "../base/apple.h"
#include "../system/apps.hpp"
#include "muffler.hpp"

#include <atomic>
#import <CoreAudio/AudioHardwareTapping.h>
#import <CoreAudio/CATapDescription.h>
#include <ranges>
#include <thread>
#include <unistd.h>

namespace cex {
namespace {

AudioObjectID default_output() { return hal::get<AudioObjectID>(kAudioObjectSystemObject, hal::property(kAudioHardwarePropertyDefaultOutputDevice)).value_or(kAudioObjectUnknown); }

// The number of channels in each input buffer. Nothing if macOS does not answer. That is not the same as no inputs: the
// first one can be a microphone, and its sound must not go to the speaker.
std::optional<std::vector<UInt32>> inputs(AudioObjectID device) {
    constexpr auto what  = hal::property(kAudioDevicePropertyStreamConfiguration, kAudioObjectPropertyScopeInput);
    constexpr auto head  = offsetof(AudioBufferList, mBuffers);
    UInt32         bytes = 0;
    if (AudioObjectGetPropertyDataSize(device, &what, 0, nullptr, &bytes) || bytes < head) return {};
    std::vector<std::byte> data(bytes);
    const auto &           buffers = *reinterpret_cast<const AudioBufferList *>(data.data());
    if (AudioObjectGetPropertyData(device, &what, 0, nullptr, &bytes, data.data()) || bytes < head + buffers.mNumberBuffers * sizeof(AudioBuffer)) return {};
    return std::span(buffers.mBuffers, buffers.mNumberBuffers) | std::views::transform(&AudioBuffer::mNumberChannels) | std::ranges::to<std::vector>();
}
// Turns the inputs of the output device off.
bool use_inputs(AudioObjectID device, AudioDeviceIOProcID proc, const TapBuffers & tap) {
    constexpr auto         what = hal::property(kAudioDevicePropertyIOProcStreamUsage, kAudioObjectPropertyScopeInput);
    std::vector<std::byte> bytes(offsetof(AudioHardwareIOProcStreamUsage, mStreamIsOn) + tap.count * sizeof(UInt32));
    auto &                 usage = *reinterpret_cast<AudioHardwareIOProcStreamUsage *>(bytes.data());
    usage.mIOProc                = reinterpret_cast<void *>(proc);
    usage.mNumberStreams         = UInt32(tap.count);
    for (size_t i = tap.first; i < tap.count; ++i) usage.mStreamIsOn[i] = 1;
    return AudioObjectSetPropertyData(device, &what, 0, nullptr, UInt32(bytes.size()), bytes.data()) == noErr;
}

}  // namespace

bool is_ours(uint32_t process) {
    const auto pid    = hal::get<pid_t>(process, hal::property(kAudioProcessPropertyPID));
    const auto bundle = hal::text(process, kAudioProcessPropertyBundleID);
    return !pid || *pid == ::getpid() || (!bundle.empty() && bundle == bundle_id());
}

struct Muffle::Tap : NoCopy {
    AudioObjectID          output = kAudioObjectUnknown, tap = kAudioObjectUnknown, device = kAudioObjectUnknown;
    AudioDeviceIOProcID    proc = nullptr;
    TapBuffers             buffers;
    bool                   running = false;
    std::atomic<bool>      on      = false;
    std::optional<Muffler> muffler;  // The audio thread uses it while `running` is true.

    ~Tap() {
        halt();
        if (proc) AudioDeviceDestroyIOProcID(device, proc);
        if (device) AudioHardwareDestroyAggregateDevice(device);
        if (tap) AudioHardwareDestroyProcessTap(tap);
    }
    bool halt() { return !std::exchange(running, false) || AudioDeviceStop(device, proc) == noErr; }

    static Result<std::unique_ptr<Tap>> create(AudioObjectID output) {
        auto             t    = std::make_unique<Tap>();
        const auto       uid  = hal::text(output, kAudioDevicePropertyDeviceUID);
        NSMutableArray * ours = [NSMutableArray new];
        for (const auto p : hal::list<AudioObjectID>(kAudioObjectSystemObject, hal::property(kAudioHardwarePropertyProcessObjectList)))
            if (is_ours(p)) [ours addObject:@(p)];
        if (uid.empty() || !ours.count) return fail("no output device");
        t->output = output;

        // All apps except Cex. macOS mutes their own way to the device while the tap runs.
        CATapDescription * what = [[CATapDescription alloc] initStereoGlobalTapButExcludeProcesses:ours];
        what.name               = @"Cex";
        what.privateTap         = YES;
        what.muteBehavior       = CATapMutedWhenTapped;
        if (@available(macOS 26.0, *))
            if (const auto id = bundle_id(); !id.empty()) what.bundleIDs = @[ ns(id) ];  // Our programs that start later.
        if (const auto s = AudioHardwareCreateProcessTap(what, &t->tap)) return fail("cannot tap the system audio (status {})", s);

        // A private device that plays on the output device and has the tap as an input.
        NSDictionary * parts = @{
            @kAudioAggregateDeviceNameKey : @"Cex Muffle",
            @kAudioAggregateDeviceUIDKey : [ns(kOwnDevice) stringByAppendingString:NSUUID.UUID.UUIDString],
            @kAudioAggregateDeviceMainSubDeviceKey : ns(uid),
            @kAudioAggregateDeviceIsPrivateKey : @YES,
            @kAudioAggregateDeviceIsStackedKey : @NO,
            @kAudioAggregateDeviceTapAutoStartKey : @NO,
            @kAudioAggregateDeviceSubDeviceListKey : @[ @{ @kAudioSubDeviceUIDKey : ns(uid) } ],
            @kAudioAggregateDeviceTapListKey : @[ @{ @kAudioSubTapUIDKey : what.UUID.UUIDString, @kAudioSubTapDriftCompensationKey : @YES } ],
        };
        if (const auto s = AudioHardwareCreateAggregateDevice((__bridge CFDictionaryRef) parts, &t->device)) return fail("cannot make the device (status {})", s);
        const auto buffers = t->find();
        if (!buffers) return fail("the device has no tap");
        t->buffers = *buffers;
        if (const auto s = AudioDeviceCreateIOProcID(t->device, on_audio, t.get(), &t->proc)) return fail("cannot use the device (status {})", s);
        if (buffers->first && !use_inputs(t->device, t->proc, *buffers)) return fail("cannot turn the microphone off");
        return t;
    }
    // Where the tap is now.
    [[nodiscard]] std::optional<TapBuffers> find() const {
        const auto theirs = inputs(output), ours = inputs(device);
        return theirs && ours ? find_tap(*theirs, *ours) : std::nullopt;
    }

    static OSStatus on_audio(AudioObjectID, const AudioTimeStamp *, const AudioBufferList * in, const AudioTimeStamp *, AudioBufferList * out, const AudioTimeStamp *, void * self) {
        auto & t = *static_cast<Tap *>(self);
        muffle(*in, t.buffers, *out, *t.muffler, t.on.load(std::memory_order_relaxed));
        return noErr;
    }
};

Muffle::Muffle()  = default;
Muffle::~Muffle() = default;

Result<> Muffle::start() {
    const auto output = default_output();
    if (!tap_ || tap_->output != output || tap_->find() != tap_->buffers) {
        tap_.reset();
        auto t = Tap::create(output);
        if (!t) return std::unexpected(t.error());
        tap_ = std::move(*t);
    }
    tap_->on = true;
    if (tap_->running) return {};  // The next dictation starts during the fade.
    const auto rate = hal::get<Float64>(tap_->device, hal::property(kAudioDevicePropertyNominalSampleRate));
    if (!rate || !(*rate >= 8'000 && *rate <= 768'000)) return tap_.reset(), fail("the device has an unknown rate");
    tap_->muffler.emplace(*rate);
    if (const auto s = AudioDeviceStart(tap_->device, tap_->proc)) return tap_.reset(), fail("cannot start the device (status {})", s);
    tap_->running = true;
    return {};
}

void Muffle::stop(const Fn<bool()> & again) {
    if (!tap_) return;
    tap_->on = false;
    for (int i = 0; i < 32; ++i) {  // The sound is clear after 280 ms.
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        if (again()) return;
    }
    if (!tap_->halt()) tap_.reset();
}
void Muffle::forget() { tap_.reset(); }

}  // namespace cex
