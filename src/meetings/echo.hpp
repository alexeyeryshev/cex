// Removes the voices of the others from the microphone track.
//
// Without headphones, the microphone also hears the speakers of the Mac, and the speech model writes these words a second
// time. Two signs tell an echo from the voice of the user: the loudness of the microphone follows the loudness of the system
// track, and the words are the same.
#pragma once
#include "meeting.hpp"

namespace cex {

// The loudness of both tracks, for each 20 ms. Three hours need 2 MB.
class MeetingLevels {
  public:
    void add(MeetingTrack track, std::span<const float> pcm);
    void skip(MeetingTrack track, int64_t samples);  // Silence.
    [[nodiscard]] std::span<const int16_t> of(MeetingTrack track) const { return tracks_[std::to_underlying(track)].levels; }  // In 1/256 dB.

  private:
    struct Track {
        std::vector<int16_t> levels;
        double               squares = 0;  // Of the frame that is not complete.
        int                  samples = 0;
    };
    std::array<Track, 2> tracks_;
};

// Returns the number of utterances that it removed. The lines are in the order of time.
int64_t remove_echoes(std::vector<MeetingLine> & lines, const MeetingLevels & levels);

}  // namespace cex
