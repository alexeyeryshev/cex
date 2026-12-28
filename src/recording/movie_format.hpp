// The size and the time stamps of a recorded movie. Plain C++ without a framework.
#pragma once
#include "../store/settings.hpp"

#include <chrono>

namespace cex::rec {

using Nanos = std::chrono::nanoseconds;

struct Pixels {
    int            w = 0, h = 0;
    constexpr bool operator==(const Pixels &) const = default;
};

// The size of the movie for a source of this size. The encoders need even sides. A tiny source grows to 36 pixels.
// `max_height` 0 means no limit.
Pixels fit_size(Pixels source, int max_height);
// Makes the movie smaller if common players cannot play this size with this codec.
Pixels playable_size(Pixels size, VideoCodec codec);
// Bits in a second. `quality` 1 is right for a screen with text.
int bit_rate(Pixels size, int frame_rate, VideoCodec codec, double quality = 1);

// The pauses of a recording. The samples have the time of the clock of the Mac, and the movie has no gaps.
class Pauses {
  public:
    void begin(Nanos at) {
        if (!active()) gaps_.push_back({ at, Nanos::max() });
    }
    void end(Nanos at) {
        if (active()) gaps_.back().to = std::max(at, gaps_.back().from);
    }
    [[nodiscard]] bool active() const { return !gaps_.empty() && gaps_.back().to == Nanos::max(); }
    [[nodiscard]] bool contains(Nanos t) const;
    // The time without the pauses before it. During a pause, this time stands still.
    [[nodiscard]] Nanos movie_time(Nanos t) const;

  private:
    struct Gap {
        Nanos from, to;
    };
    std::vector<Gap> gaps_;
};

}  // namespace cex::rec
