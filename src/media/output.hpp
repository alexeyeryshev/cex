// The output devices of macOS, and the audio of other apps. `OtherAudioGuard` uses it on its own thread. The tests replace it.
#pragma once
#include "../base/async.hpp"

namespace cex {

class Output : NoCopy {
  public:
    virtual ~Output() = default;
    virtual std::string device() = 0;  // The uid of the default output device.
    // Runs `changed` on the main thread after a change of the default device, as long as the result lives.
    virtual std::shared_ptr<void> watch(Fn<void()> changed) = 0;
    virtual bool                  playing()                 = 0;  // Another app plays now.

    // Empty or false if the device is not there now, or if it does not have this control.
    virtual std::optional<float> volume(const std::string & device)                   = 0;
    virtual bool                 set_volume(const std::string & device, float volume) = 0;
    virtual std::optional<bool>  muted(const std::string & device)                    = 0;
    virtual bool                 set_muted(const std::string & device, bool on)       = 0;

    // The low-pass filter for all other apps. `again` is true if the next dictation starts before the end of the fade.
    virtual bool muffle()                              = 0;
    virtual void unmuffle(const Fn<bool()> & again) = 0;
    virtual void forget_muffle()                       = 0;  // Frees the filter, which stays ready for the next dictation.

    // Pauses the media players that play now, until the result ends.
    virtual std::shared_ptr<void> pause_players() = 0;
};
std::unique_ptr<Output> system_output();

}  // namespace cex
