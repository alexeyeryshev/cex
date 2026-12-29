#include "pauses.hpp"

#include "file.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <numeric>

namespace cex {

constexpr size_t kFrame = kSampleRate / 50;

Level level_of(std::span<const float> samples) {
    if (samples.empty()) return {};
    const double mean   = std::accumulate(samples.begin(), samples.end(), 0.0) / static_cast<double>(samples.size());
    double       energy = 0, peak = 0;
    for (const float v : samples) {
        const double x = v - mean;
        energy += x * x;
        peak = std::max(peak, std::abs(x));
    }
    return { static_cast<float>(peak), static_cast<float>(std::sqrt(energy / static_cast<double>(samples.size()))) };
}

namespace {
// Speech is well above the room for 4 frames or more. A sound that is always loud, such as a voice near the microphone,
// needs 5 frames.
std::optional<SampleRange> find_speech(std::span<const float> pcm) {
    constexpr float    kAboveRoom = 12, kBelowVoice = 30, kQuietest = -85, kLoud = -37;
    std::vector<float> levels;
    Loudness           all(pcm.size());
    for (size_t at = 0; at + kFrame <= pcm.size(); at += kFrame) all.add(levels.emplace_back(loudness_of(pcm.subspan(at, kFrame))), kFrame);
    const float limit = std::max({ all.room() + kAboveRoom, all.voice() - kBelowVoice, kQuietest });
    int         run = 0, loud_run = 0;
    bool        found = false;
    SampleRange range{ pcm.size(), 0 };
    for (size_t i = 0; i < levels.size(); ++i) {
        const bool speech = levels[i] > limit, loud = levels[i] > kLoud;
        run      = speech ? run + 1 : 0;
        loud_run = loud ? loud_run + 1 : 0;
        found    = found || run >= 4 || loud_run >= 5;
        if (speech || loud) range = { std::min(range.begin, i * kFrame), (i + 1) * kFrame };
    }
    return found ? std::optional(range) : std::nullopt;
}

// The usual level of each tenth of a second.
std::vector<float> middle_levels(std::span<const float> levels) {
    std::vector<float> out;
    for (size_t at = 0; at + 5 <= levels.size(); ++at) {
        std::array<float, 5> five{};
        std::ranges::copy(levels.subspan(at, 5), five.begin());
        out.push_back(middle_of(five));
    }
    return out;
}

// The quietest tenth of a second in a pause. The end of a sentence can be so soft that it is a part of the pause, so the
// middle of the pause can be a word. The middle is only the best one of equal places.
size_t quietest_frame(std::span<const float> levels) {
    constexpr size_t kWide     = 5;
    constexpr float  kPerFrame = 0.05f;  // dB
    const size_t     middle    = levels.size() / 2;
    size_t           best      = middle;
    float            least     = INFINITY;
    for (size_t at = kWide / 2; at + kWide / 2 < levels.size(); ++at) {
        const auto  around   = levels.subspan(at - kWide / 2, kWide);
        const float distance = static_cast<float>(std::max(at, middle) - std::min(at, middle));
        const float level    = std::reduce(around.begin(), around.end()) / kWide + kPerFrame * distance;
        if (level < least) least = level, best = at;
    }
    return best;
}

// The center of the quietest tenth of a second. The tenths before and after it count less: a gap in a word is short, and a
// pause between two words is longer.
size_t quietest_place(std::span<const float> pcm, size_t from, size_t to) {
    constexpr size_t kTenth = kSampleRate / 10;
    const auto       energy = [&](size_t at) {
        float sum = 0;
        for (size_t i = at; i < at + kTenth; i += 4) sum += pcm[i] * pcm[i];
        return sum;
    };
    size_t best  = to;
    float  least = INFINITY;
    for (size_t at = from; at + 3 * kTenth <= to; at += kFrame) {
        const float now = energy(at) + 4 * energy(at + kTenth) + energy(at + 2 * kTenth);
        if (now < least) least = now, best = at + 3 * kTenth / 2;
    }
    return best;
}
}  // namespace

float middle_of(std::array<float, 5> levels) {
    std::ranges::nth_element(levels, levels.begin() + 2);
    return levels[2];
}

std::optional<SampleRange> speech_range(std::span<const float> pcm) { return find_speech(pcm); }
bool                       has_speech(std::span<const float> pcm) { return find_speech(pcm).has_value(); }
bool                       is_silent(std::span<const float> pcm, float room) {
    std::vector<float> levels;
    for (size_t at = 0; at + kFrame / 2 <= pcm.size(); at += kFrame) levels.push_back(loudness_of(pcm.subspan(at, std::min(kFrame, pcm.size() - at))));
    const auto  middle = middle_levels(levels);
    const float quiet  = std::ranges::fold_left(middle, room, std::ranges::min);  // Without a pause before, the room is only known now.
    const bool  loud   = std::ranges::adjacent_find(levels, [&](float a, float b) { return std::min(a, b) > quiet + kAudible; }) != levels.end();
    return !loud && std::ranges::none_of(middle, [&](float level) { return level > quiet + kSoft; });
}

std::vector<std::span<const float>> split_audio(std::span<const float> pcm, size_t window) {
    window              = std::max<size_t>(window, 2 * kSampleRate);
    const size_t search = std::min<size_t>(window / 3, 6 * kSampleRate);
    std::vector<std::span<const float>> parts;
    while (pcm.size() > window) {
        const size_t to = std::min(window, (pcm.size() + search) / 2);  // The last two parts have about the same length.
        parts.push_back(pcm.first(quietest_place(pcm, to - search, to)));
        pcm = pcm.subspan(parts.back().size());
    }
    if (!pcm.empty()) parts.push_back(pcm);
    return parts;
}

bool PauseCutter::is_speech(float level) {
    constexpr float kAboveRoom = 12, kBelowVoice = 30;
    loudness_.add(level, kFrame);
    loud_frames_ = level > std::max(loudness_.room() + kAboveRoom, loudness_.voice() - kBelowVoice) ? loud_frames_ + 1 : 0;
    return loud_frames_ >= 2;  // A click does not end a pause.
}
size_t              PauseCutter::silence() const { return pause_.size() * kFrame; }
std::vector<size_t> PauseCutter::add(std::span<const float> pcm) {
    std::vector<size_t> cuts;
    while (!pcm.empty()) {
        const size_t n = std::min(pcm.size(), kFrame - frame_.size());
        frame_.append_range(pcm.first(n));
        pcm = pcm.subspan(n);
        if (frame_.size() < kFrame) break;
        position_ += kFrame;
        const float level = loudness_of(frame_);
        frame_.clear();
        if (is_speech(level)) heard_ = true, pause_.clear();
        else if (heard_) pause_.push_back(level);
        const size_t  length = position_ - begin_;
        const int64_t ms     = std::clamp(samples_to_ms(length), rules_.fall_ms, rules_.long_ms);
        const int64_t pause  = rules_.pause_ms - (rules_.pause_ms - rules_.short_pause_ms) * (ms - rules_.fall_ms) / (rules_.long_ms - rules_.fall_ms);
        if (length < ms_to_samples(rules_.shortest_ms) || silence() < ms_to_samples(pause)) continue;
        const auto part = std::span(pause_).last(std::min(pause_.size(), length / kFrame));
        begin_          = position_ - (part.size() - quietest_frame(part)) * kFrame;
        cuts.push_back(begin_);
        pause_.clear();
        heard_ = false;
    }
    return cuts;
}

}  // namespace cex
