// Cuts the sound of a track into parts for the speech model.
//
// A part ends at the first pause after 6 seconds. Without a pause until 14 seconds, it ends in the quietest breath, or at
// 14 seconds with an overlap of 2 seconds. A part without speech is dropped.
#pragma once
#include "../audio/pauses.hpp"

namespace cex {

class MeetingChunker {
  public:
    // Positions in samples from the start of the track.
    struct Part {
        int64_t begin = 0, end = 0;                // For the speech model.
        int64_t speech_begin = 0, speech_end = 0;  // From the first to the last sound of speech, for the time of the line.
        bool    overlaps = false;                  // The part before this one has the first 2 seconds too.
    };
    explicit MeetingChunker(int64_t start = 0) : origin_(start), start_(start) {}
    std::vector<Part> add(std::span<const float> pcm);  // Returns the parts that are complete now.
    std::vector<Part> finish();                         // The sound ends. After a gap, start a new chunker.

  private:
    bool cut();
    void take(size_t samples, size_t overlap);

    int64_t              origin_;       // The first sample of `cutter_`.
    int64_t              start_;        // The first sample of the current part,
    std::vector<float>   pcm_;          // its sound,
    size_t               overlap_ = 0;  // and the samples that the last part has too.
    PauseCutter          cutter_{ PauseCutter::kMeeting };
    std::vector<int64_t> pauses_;       // In the current part.
    std::vector<Part>    parts_;        // For the next result.
};

}  // namespace cex
