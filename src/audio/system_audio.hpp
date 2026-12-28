// The sound that other apps play, for meetings. It needs the permission for system audio. Main thread only.
#pragma once
#include "microphone.hpp"

namespace cex {

class SystemAudio : NoCopy {
  public:
    ~SystemAudio();
    // 16 kHz mono blocks on the main thread, as long as the result lives. The audio starts some milliseconds later, and it
    // continues after a change of the output device. `lost` runs one time if macOS does not give the audio, or stops it.
    static Result<std::unique_ptr<SystemAudio>> listen(Fn<void(const AudioBlock &)> block, Fn<void(const std::string & reason)> lost);

  private:
    SystemAudio();
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace cex
