// Which microphone a recording uses, and the part of CoreAudio that `Microphone` needs. The tests replace that part.
#pragma once
#include "microphone.hpp"
#include "tape.hpp"

namespace cex {

// The names of the audio devices that Cex makes start with this text. They are not microphones.
inline constexpr std::string_view kOwnDevice = "local.cex.";

struct Inputs {
    std::vector<InputDevice> devices;
    std::string              standard;  // The uid of the default input of the system.
    [[nodiscard]] const InputDevice * find(std::string_view uid) const;
    bool                              operator==(const Inputs &) const = default;
};
// The microphone for the options. With `failed`, the best one without that device.
const InputDevice * choose_input(const Inputs & inputs, const Microphone::Options & options, std::string_view failed = {});

class InputHardware : NoCopy {
  public:
    virtual ~InputHardware() = default;
    virtual Inputs inputs()  = 0;
    // The device runs until the last copy of `running` ends.
    struct Open {
        std::shared_ptr<Tape> tape;
        std::shared_ptr<void> running;
    };
    // `ready` and `lost` run on the main thread. `lost`: the device ended, or its rate changed.
    virtual Result<Open> open(const std::string & uid, Fn<void()> ready, Fn<void()> lost) = 0;
    // Runs `changed` on the main thread after a change of the devices, until the result ends.
    virtual std::shared_ptr<void> watch(Fn<void()> changed) = 0;
};
std::unique_ptr<InputHardware> system_inputs();

}  // namespace cex
