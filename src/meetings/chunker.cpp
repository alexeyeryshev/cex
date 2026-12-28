#include "chunker.hpp"

#include "../audio/file.hpp"

#include <algorithm>
#include <cmath>
#include <numeric>

namespace cex {
namespace {

constexpr size_t kFrame    = kSampleRate / 50;
constexpr size_t kShortest = 3 * kSampleRate, kGood = 6 * kSampleRate, kLongest = 14 * kSampleRate, kOverlap = 2 * kSampleRate, kShortestEnd = 4'800;

// The middle of the quietest 160 ms after 6 seconds, if this place is 10 dB quieter than the voice.
std::optional<size_t> find_breath(std::span<const float> pcm) {
    constexpr size_t   kWindow = 8;
    std::vector<float> levels;
    for (size_t at = 0; at + kFrame <= kLongest; at += kFrame) levels.push_back(20 * std::log10(std::max(level_of(pcm.subspan(at, kFrame)).rms, 1e-9f)));
    auto sorted = levels;
    std::ranges::nth_element(sorted, sorted.begin() + std::ssize(sorted) * 3 / 4);
    const float           quiet = sorted[sorted.size() * 3 / 4] - 10;
    std::optional<size_t> best;
    float                 least = INFINITY;
    for (size_t i = kGood / kFrame; i + kWindow <= levels.size(); ++i) {
        const auto  window = std::span(levels).subspan(i, kWindow);
        const float sum    = std::reduce(window.begin(), window.end());
        if (std::ranges::max(window) <= quiet && sum < least) least = sum, best = (i + kWindow / 2) * kFrame;
    }
    return best;
}

}  // namespace

std::vector<MeetingChunker::Part> MeetingChunker::add(std::span<const float> pcm) {
    while (!pcm.empty()) {
        const auto step = pcm.first(std::min(pcm.size(), kFrame));
        pcm             = pcm.subspan(step.size());
        pcm_.append_range(step);
        for (const size_t pause : cutter_.add(step)) pauses_.push_back(origin_ + static_cast<int64_t>(pause));
        while (cut()) {}
    }
    return std::exchange(parts_, {});
}

bool MeetingChunker::cut() {
    if (pcm_.size() < kGood) return false;
    const bool full  = pcm_.size() >= kLongest;
    const auto pause = std::ranges::lower_bound(pauses_, start_ + static_cast<int64_t>(full ? kShortest : kGood));
    if (pause != pauses_.end()) take(static_cast<size_t>(*pause - start_), 0);
    else if (!full) return false;
    else if (const auto breath = find_breath(pcm_)) take(*breath, 0);
    else take(kLongest, kOverlap);
    return true;
}

std::vector<MeetingChunker::Part> MeetingChunker::finish() {
    if (pcm_.size() > overlap_ && pcm_.size() >= kShortestEnd) take(pcm_.size(), 0);
    return std::exchange(parts_, {});
}

void MeetingChunker::take(size_t samples, size_t overlap) {
    const auto at     = [this](size_t offset) { return start_ + static_cast<int64_t>(offset); };
    const auto speech = speech_range(std::span(pcm_).first(samples));
    const bool part   = speech && speech->end > overlap_;
    if (part) parts_.push_back({ at(0), at(samples), at(std::max(speech->begin, overlap_ / 2)), at(speech->end), overlap_ > 0 });
    start_   = at(samples - overlap);
    overlap_ = part ? overlap : 0;
    pcm_.erase(pcm_.begin(), pcm_.begin() + static_cast<ptrdiff_t>(samples - overlap));
    std::erase_if(pauses_, [this](int64_t p) { return p <= start_; });
    cutter_.cut(static_cast<size_t>(start_ - origin_));  // The length of a part tells which pause is long enough.
}

}  // namespace cex
