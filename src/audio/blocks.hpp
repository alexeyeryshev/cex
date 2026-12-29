// Makes the blocks that a listener gets: 16 kHz mono audio with its level.
#pragma once
#include "microphone.hpp"
#include "pauses.hpp"

namespace cex {

// Converts mono audio of any rate to 16 kHz with a windowed sinc filter. The input can come in parts of any size.
class Resampler {
  public:
    explicit Resampler(double rate);
    std::vector<float> add(std::span<const float> in);

  private:
    size_t             up_, down_, taps_ = 0;  // 16 kHz is the input rate * up / down. Each of the `up` phases has a row of taps.
    std::vector<float> filter_, waiting_;
    size_t             at_ = 0;  // The time of the next output, in 1/up of an input sample.
};

// Compares the level with the noise of the room and with the voice of the speaker.
class VoiceGate {
  public:
    struct Flags {
        bool speech = false, quiet = false, silent = false;
    };
    void  begin() { loudness_.clear(), last_ = {}; }  // A new recording. Give it the sound of the room first.
    Flags add(std::span<const float> pcm);

  private:
    Loudness             loudness_{ 5 * 16'000 };
    std::array<float, 5> last_{};  // The levels of the last tenth of a second.
};

class BlockMaker {
  public:
    BlockMaker(double rate, VoiceGate & gate) : rate_(rate), resampler_(rate), gate_(gate) {}
    void add(std::span<const float> samples, const Fn<void(const AudioBlock &)> & block);

  private:
    double      rate_;
    Resampler   resampler_;
    VoiceGate & gate_;
};

}  // namespace cex
