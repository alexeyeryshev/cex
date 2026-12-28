// Turns the recorded strokes, clicks, and words into the parts that an agent reads: marks, a few still pictures, and the
// words that belong to each picture.
//
//     Annotation a{ .duration_ms = 12'000, .transcript = ..., .strokes = ..., .events = ... };
//     describe(a);                                 // Adds marks, keyframes, and the crop.
//     std::vector<Still> stills = stills_of(a);    // What to draw on each picture.
//     drop_missing(a, [&](const Keyframe & k) { return written(k.file); });
#pragma once
#include "package.hpp"

namespace cex::annotate {

inline constexpr int64_t kLaserTime = 420;  // The trace of the laser pointer is visible for this time after its end.

// The most pictures for a capture: 6 for a short one, and one more for each 20 seconds, up to 12.
size_t keyframe_budget(int64_t duration_ms);

void describe(Annotation & a);
// Removes the keyframes without a picture. Their words go to the other keyframes.
void drop_missing(Annotation & a, const Fn<bool(const Keyframe &)> & exists);

struct Badge {
    std::string label;
    Box         box;  // Of the mark.
};
struct Still {
    std::string         file = {};  // Inside the folder of the package.
    int64_t             t    = 0;
    Box                 crop = { 0, 0, 1, 1 };
    std::vector<Stroke> strokes = {};
    std::vector<Badge>  badges  = {};
};
std::vector<Still> stills_of(const Annotation & a);

// Gives each word a time from its length, for a model that has no word times.
Transcript spread_words(std::string_view text, int64_t t0, int64_t t1);
// Sentences, from the times of the words.
std::vector<Words> segments_of(std::span<const Words> words);

}  // namespace cex::annotate
