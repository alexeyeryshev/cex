// The microphone. It runs while someone listens, or all the time if the user wants it ready.
//
//     listener = microphone.listen(240ms, [this](const AudioBlock & b) { recording.append_range(b.pcm); });
//     listener.reset();   // Stops the audio for this listener.
//
// Main thread only. The blocks arrive on the main thread.
#pragma once
#include "../base/clock.hpp"
#include "../base/signal.hpp"

#include <span>

namespace cex {

struct InputDevice {
    std::string uid, name;
    bool        bluetooth = false, built_in = false;
    bool        operator==(const InputDevice &) const = default;
};
struct Inputs {
    std::vector<InputDevice> devices;
    std::string              standard;            // The uid of the default input of the system.
    bool                     lid_closed = false;  // Then the built-in microphone records silence.
    [[nodiscard]] const InputDevice * find(std::string_view uid) const;
    [[nodiscard]] bool                off(const InputDevice & d) const { return lid_closed && d.built_in; }
    bool                              operator==(const Inputs &) const = default;
};
// These two ask macOS now. The first call in a process takes about 40 ms.
std::vector<InputDevice>   input_devices();
std::optional<InputDevice> default_input_device();  // Of the system.

struct AudioBlock {
    std::span<const float> pcm;               // 16 kHz mono, about 20 ms.
    float                  peak = 0, rms = 0;  // Linear, without the DC part.
    bool                   speech = false;     // Louder than the room.
    bool                   quiet  = false;     // Clearly a pause.
    bool                   silent = false;     // For a tenth of a second, not even a soft sound. A click does not count.
    std::span<const float> original;           // The same sound before the conversion, for an archive.
    double                 original_rate = 0;
};
class InputHardware;

class Microphone : NoCopy {
  public:
    struct Options {
        std::string device;                  // The uid of a device. Empty: the default of the system.
        bool        avoid_bluetooth = true;  // Use the built-in microphone while the default is a Bluetooth headset.
        bool        keep_open       = false;  // A Bluetooth headset stays open only for 20 s after a recording.
        bool        operator==(const Options &) const = default;
    };
    Microphone();
    explicit Microphone(std::unique_ptr<InputHardware> hardware);  // For tests.
    ~Microphone();
    // During a recording, a change of the options waits for its end. With `keep_open`, the microphone starts now, so call
    // this after the user gave the permission.
    void configure(const Options & options);
    // All microphones. The first call asks macOS in the background, and its result is empty; `devices_changed` tells when
    // the answer is here.
    [[nodiscard]] const Inputs & inputs() const;
    [[nodiscard]] bool           open() const;
    [[nodiscard]] int            rate() const;  // Of the device that is open, or that was open. 0: none yet.

    class Listener : NoCopy {
      public:
        ~Listener();
        // Calls the function for the audio until now. Use it before the end of a recording: otherwise the last 20 ms are lost.
        void flush();

      private:
        friend class Microphone;
        struct State;
        std::shared_ptr<State> state_;
    };
    // If the microphone runs already, the first blocks hold the audio of the time `before` this call, and the function gets
    // them now. If not, the audio starts when the device is ready. `failed` reports a device that does not start.
    Result<std::unique_ptr<Listener>> listen(std::chrono::milliseconds before, Fn<void(const AudioBlock &)> block);

    Signal<>                    devices_changed;  // A device came or went, the default changed, or the user moved the lid.
    Signal<const std::string &> failed;           // A recording has no microphone: none starts, or it stopped and no other one replaced it.

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace cex
