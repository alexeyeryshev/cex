// Small tools for the device layer of CoreAudio (HAL).
#pragma once
#include "tape.hpp"

#include <CoreAudio/CoreAudio.h>
#include <IOKit/IOKitLib.h>

namespace cex::hal {

constexpr AudioObjectPropertyAddress property(AudioObjectPropertySelector what, AudioObjectPropertyScope scope = kAudioObjectPropertyScopeGlobal) {
    return { what, scope, kAudioObjectPropertyElementMain };
}
template <class T> std::optional<T> get(AudioObjectID object, const AudioObjectPropertyAddress & what) {
    T      value{};
    UInt32 bytes = sizeof value;
    return AudioObjectGetPropertyData(object, &what, 0, nullptr, &bytes, &value) == noErr && bytes == sizeof value ? std::optional(value) : std::nullopt;
}
template <class T> std::vector<T> list(AudioObjectID object, const AudioObjectPropertyAddress & what) {
    UInt32 bytes = 0;
    if (AudioObjectGetPropertyDataSize(object, &what, 0, nullptr, &bytes)) return {};
    std::vector<T> values(bytes / sizeof(T));
    bytes = static_cast<UInt32>(values.size() * sizeof(T));
    if (AudioObjectGetPropertyData(object, &what, 0, nullptr, &bytes, values.data())) return {};
    values.resize(bytes / sizeof(T));  // The list can become shorter between the two calls.
    return values;
}
std::string text(AudioObjectID object, AudioObjectPropertySelector what);

// Runs a function on the main thread after a change of a property, until the destructor.
class Watch : NoCopy {
  public:
    Watch(AudioObjectID object, AudioObjectPropertySelector what, Fn<void()> changed);
    ~Watch();

  private:
    AudioObjectID                    object_;
    AudioObjectPropertyAddress       what_;
    std::shared_ptr<Fn<void()>>      changed_;
    AudioObjectPropertyListenerBlock block_;
};

// The lid of a MacBook. macOS still lists the built-in microphone while the lid is closed, but it records silence.
bool lid_is_closed();
class LidWatch : NoCopy {
  public:
    explicit LidWatch(Fn<void()> changed);  // On the main thread. Also for a change of the energy settings.
    ~LidWatch();

  private:
    Fn<void()>            changed_;
    IONotificationPortRef port_;
    io_object_t           notification_ = IO_OBJECT_NULL;
};

// Runs the input of a device. Its audio thread writes the average of the channels into a tape.
class Capture : NoCopy {
  public:
    static Result<std::shared_ptr<Capture>> start(AudioObjectID device, const AudioStreamBasicDescription & format, Fn<void()> ready);
    ~Capture();  // After this, the audio thread does not use the tape.
    std::shared_ptr<Tape> tape;

  private:
    Capture() = default;
    static OSStatus on_audio(AudioObjectID, const AudioTimeStamp *, const AudioBufferList * in, const AudioTimeStamp *, AudioBufferList *, const AudioTimeStamp *, void * self);
    AudioObjectID       device_ = kAudioObjectUnknown;
    AudioDeviceIOProcID proc_   = nullptr;
};

// Writes the average of the first 8 channels. Damaged samples become silence. For the audio thread: no locks, no memory.
void write_mono(const AudioBufferList & in, Tape & tape);

}  // namespace cex::hal
