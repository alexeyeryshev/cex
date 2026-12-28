#include "pauses.hpp"

#include "file.hpp"

#include <algorithm>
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
constexpr float kSmallestPeak = 0.003f;

// Speech lasts for 4 frames or more. A sound that is always loud, such as a voice near the microphone, needs 5 frames.
std::optional<SampleRange> find_speech(std::span<const float> pcm, bool stop_at_first) {
    if (pcm.size() < 800 || level_of(pcm).peak < kSmallestPeak) return {};
    float       room  = 0.002f;
    int         run = 0, loud_run = 0;
    bool        found = false;
    SampleRange range{ pcm.size(), 0 };
    for (size_t at = 0; at + kFrame <= pcm.size(); at += kFrame) {
        const auto [peak, rms] = level_of(pcm.subspan(at, kFrame));
        const bool speech = rms >= std::max(room * 2.6f, 0.0025f) && peak >= kSmallestPeak, loud = rms >= 0.014f;
        run      = speech ? run + 1 : 0;
        loud_run = loud ? loud_run + 1 : 0;
        if (!speech) room = room * 0.92f + rms * 0.08f;
        if (speech || loud) range = { std::min(range.begin, at), at + kFrame };
        found = found || run >= 4 || loud_run >= 5;
        if (found && stop_at_first) break;
    }
    return found ? std::optional(range) : std::nullopt;
}

// The center of the quietest tenth of a second.
size_t quietest_place(std::span<const float> pcm, size_t from, size_t to) {
    constexpr size_t kWindow = kSampleRate / 10;
    size_t           best    = to;
    float            least   = INFINITY;
    for (size_t at = from; at + kWindow <= to; at += kFrame) {
        float energy = 0;
        for (size_t i = at; i < at + kWindow; i += 4) energy += pcm[i] * pcm[i];
        if (energy < least) least = energy, best = at + kWindow / 2;
    }
    return best;
}
}  // namespace

std::optional<SampleRange> speech_range(std::span<const float> pcm) { return find_speech(pcm, false); }
bool                       has_speech(std::span<const float> pcm) { return find_speech(pcm, true).has_value(); }

std::vector<std::span<const float>> split_audio(std::span<const float> pcm, size_t window) {
    constexpr size_t kSearch = 6 * kSampleRate;
    window                   = std::max<size_t>(window, 2 * kSampleRate);
    std::vector<std::span<const float>> parts;
    while (pcm.size() > window) {
        const size_t cut = quietest_place(pcm, window - (window > kSearch ? kSearch : window / 3), window);
        parts.push_back(pcm.first(cut > kSampleRate ? cut : window));
        pcm = pcm.subspan(parts.back().size());
    }
    if (!pcm.empty()) parts.push_back(pcm);
    return parts;
}

// The floor falls at once and rises slowly, so it follows the quietest sound of the last seconds.
bool PauseCutter::is_speech(std::span<const float> frame) {
    constexpr float kLowest = -90, kRise = 0.06f, kAboveFloor = 12, kQuietestSpeech = -55;
    const float     rms = level_of(frame).rms, level = 20 * std::log10(std::max(rms, 1e-9f));
    floor_              = position_ > kFrame && level >= floor_ ? floor_ + kRise : std::max(level, kLowest);
    return level > std::max(floor_ + kAboveFloor, kQuietestSpeech);
}
std::vector<size_t> PauseCutter::add(std::span<const float> pcm) {
    std::vector<size_t> cuts;
    while (!pcm.empty()) {
        const size_t n = std::min(pcm.size(), kFrame - frame_.size());
        frame_.append_range(pcm.first(n));
        pcm = pcm.subspan(n);
        if (frame_.size() < kFrame) break;
        position_ += kFrame;
        const bool speech = is_speech(frame_);
        frame_.clear();
        if (speech) heard_ = true;
        silence_ = speech || !heard_ ? 0 : silence_ + kFrame;
        const size_t  length = position_ - begin_;
        const int64_t ms     = std::clamp(samples_to_ms(length), rules_.fall_ms, rules_.long_ms);
        const int64_t pause  = rules_.pause_ms - (rules_.pause_ms - rules_.short_pause_ms) * (ms - rules_.fall_ms) / (rules_.long_ms - rules_.fall_ms);
        if (length < ms_to_samples(rules_.shortest_ms) || silence_ < ms_to_samples(pause)) continue;
        begin_ = position_ - std::min(silence_, length) / 2;  // The middle of the pause.
        cuts.push_back(begin_);
        silence_ = 0;
        heard_   = false;
    }
    return cuts;
}

}  // namespace cex
