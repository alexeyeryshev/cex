// Sends the audio of all other apps through a `Muffler`. It uses a process tap, which needs the permission for system audio.
// Not for the audio thread and not for the main thread: a call can take 100 ms.
#pragma once
#include "../base/core.hpp"

namespace cex {

// An audio process of Cex or of its other programs, or one that macOS does not describe. It is not "other audio".
bool is_ours(uint32_t process);

class Muffle : NoCopy {
  public:
    Muffle();
    ~Muffle();
    Result<> start();                         // For the default output device of now.
    void     stop(const Fn<bool()> & again);  // The audio becomes clear, then the filter ends, except if `again` is true.
    void     forget();

  private:
    struct Tap;
    std::unique_ptr<Tap> tap_;  // It stays ready after `stop`.
};

}  // namespace cex
