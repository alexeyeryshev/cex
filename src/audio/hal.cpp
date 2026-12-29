#include "hal.hpp"

#include <Block.h>
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/pwr_mgt/IOPM.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <dispatch/dispatch.h>

namespace cex::hal {

std::string text(AudioObjectID object, AudioObjectPropertySelector what) {
    const auto value = get<CFStringRef>(object, property(what));
    if (!value || !*value) return {};
    std::string out(static_cast<size_t>(CFStringGetMaximumSizeForEncoding(CFStringGetLength(*value), kCFStringEncodingUTF8)) + 1, '\0');
    if (!CFStringGetCString(*value, out.data(), static_cast<CFIndex>(out.size()), kCFStringEncodingUTF8)) out.clear();
    out.resize(std::strlen(out.c_str()));
    CFRelease(*value);
    return out;
}

Watch::Watch(AudioObjectID object, AudioObjectPropertySelector what, Fn<void()> changed) : object_(object), what_(property(what)), changed_(std::make_shared<Fn<void()>>(std::move(changed))) {
    // A change can wait in the main queue while the destructor runs, so the block does not own the function.
    const std::weak_ptr weak = changed_;
    block_                   = Block_copy(^(UInt32, const AudioObjectPropertyAddress *) {
        if (const auto f = weak.lock()) (*f)();
    });
    AudioObjectAddPropertyListenerBlock(object_, &what_, dispatch_get_main_queue(), block_);
}
Watch::~Watch() {
    AudioObjectRemovePropertyListenerBlock(object_, &what_, dispatch_get_main_queue(), block_);
    Block_release(block_);
}

static io_service_t power_service() { return IOServiceGetMatchingService(kIOMainPortDefault, IOServiceMatching("IOPMrootDomain")); }

bool lid_is_closed() {
    const io_service_t power = power_service();
    const auto         state = static_cast<CFBooleanRef>(IORegistryEntryCreateCFProperty(power, CFSTR(kAppleClamshellStateKey), nullptr, 0));
    IOObjectRelease(power);
    if (!state) return false;  // This Mac has no lid.
    const bool closed = CFBooleanGetValue(state);
    CFRelease(state);
    return closed;
}
LidWatch::LidWatch(Fn<void()> changed) : changed_(std::move(changed)), port_(IONotificationPortCreate(kIOMainPortDefault)) {
    IONotificationPortSetDispatchQueue(port_, dispatch_get_main_queue());
    const io_service_t power = power_service();
    IOServiceAddInterestNotification(
        port_, power, kIOGeneralInterest,
        [](void * self, io_service_t, natural_t message, void *) {
            if (message == kIOPMMessageClamshellStateChange) static_cast<LidWatch *>(self)->changed_();
        },
        this, &notification_);
    IOObjectRelease(power);
}
LidWatch::~LidWatch() {
    IOObjectRelease(notification_);
    IONotificationPortDestroy(port_);
}

void write_mono(const AudioBufferList & in, Tape & tape) {
    constexpr size_t kStep = 256, kChannels = 8;
    struct Channel {
        const float * samples;
        size_t        step;
    } channels[kChannels];
    size_t count = 0, frames = SIZE_MAX;
    for (UInt32 b = 0; b < in.mNumberBuffers; ++b) {
        const AudioBuffer & buffer = in.mBuffers[b];
        if (!buffer.mData || !buffer.mNumberChannels) continue;
        frames = std::min<size_t>(frames, buffer.mDataByteSize / sizeof(float) / buffer.mNumberChannels);
        for (UInt32 c = 0; c < buffer.mNumberChannels && count < kChannels; ++c) channels[count++] = { static_cast<const float *>(buffer.mData) + c, buffer.mNumberChannels };
    }
    if (!count) return;
    float mono[kStep];
    for (size_t at = 0; at < frames; at += kStep) {
        const size_t n = std::min(kStep, frames - at);
        std::fill_n(mono, n, 0.f);
        for (const auto & c : std::span(channels, count))
            for (size_t i = 0; i < n; ++i) mono[i] += c.samples[(at + i) * c.step];
        for (size_t i = 0; i < n; ++i) mono[i] = std::isfinite(mono[i]) ? mono[i] / static_cast<float>(count) : 0;
        tape.write({ mono, n });
    }
}

OSStatus Capture::on_audio(AudioObjectID, const AudioTimeStamp *, const AudioBufferList * in, const AudioTimeStamp *, AudioBufferList *, const AudioTimeStamp *, void * self) {
    if (in) write_mono(*in, *static_cast<Capture *>(self)->tape);
    return noErr;
}

Result<std::shared_ptr<Capture>> Capture::start(AudioObjectID device, const AudioStreamBasicDescription & format, Fn<void()> ready) {
    const bool floats = format.mFormatID == kAudioFormatLinearPCM && format.mFormatFlags & kAudioFormatFlagIsFloat && format.mBitsPerChannel == 32;
    if (!floats || !(format.mSampleRate >= 8'000 && format.mSampleRate <= 384'000)) return fail("the audio device has an unknown format");
    const std::shared_ptr<Capture> c(new Capture);
    c->device_ = device;
    c->tape    = std::make_shared<Tape>(format.mSampleRate, std::move(ready));

    // Small buffers: about 5 ms, so the levels are fresh and the end of a recording comes soon.
    constexpr UInt32 kFrames = 256;
    constexpr auto   buffer  = property(kAudioDevicePropertyBufferFrameSize);
    AudioObjectSetPropertyData(device, &buffer, 0, nullptr, sizeof kFrames, &kFrames);
    if (const auto s = AudioDeviceCreateIOProcID(device, on_audio, c.get(), &c->proc_)) return fail("cannot use the audio device (status {})", s);
    // A headset also has an output. It must not start, because it costs energy.
    constexpr auto outputs = property(kAudioDevicePropertyIOProcStreamUsage, kAudioObjectPropertyScopeOutput);
    const auto     streams = list<AudioObjectID>(device, property(kAudioDevicePropertyStreams, kAudioObjectPropertyScopeOutput)).size();
    if (streams) {
        std::vector<std::byte> bytes(offsetof(AudioHardwareIOProcStreamUsage, mStreamIsOn) + streams * sizeof(UInt32));
        auto &                 usage = *reinterpret_cast<AudioHardwareIOProcStreamUsage *>(bytes.data());
        usage.mIOProc                = reinterpret_cast<void *>(c->proc_);
        usage.mNumberStreams         = static_cast<UInt32>(streams);
        AudioObjectSetPropertyData(device, &outputs, 0, nullptr, static_cast<UInt32>(bytes.size()), bytes.data());
    }
    if (const auto s = AudioDeviceStart(device, c->proc_)) return fail("cannot start the audio device (status {})", s);
    return c;
}
Capture::~Capture() {
    if (!proc_) return;
    AudioDeviceStop(device_, proc_);
    AudioDeviceDestroyIOProcID(device_, proc_);
}

}  // namespace cex::hal
