#include "loudness.hpp"

#include <cmath>
#include <utility>

namespace cex {

float loudness_of(std::span<const float> pcm) {
    if (pcm.empty()) return kNoSound;
    // A high-pass filter at 150 Hz.
    constexpr float kKeep = 0.943f;
    float           before = pcm[0], y = 0;
    double          energy = 0;
    for (const float x : pcm) {
        y      = kKeep * (y + x - std::exchange(before, x));
        energy += y * y;
    }
    return std::max(kNoSound, static_cast<float>(10 * std::log10(energy / static_cast<double>(pcm.size()) + 1e-30)));
}

void Loudness::add(float level, size_t samples) {
    if (samples == 0 || (level <= kNoSound && empty())) return;  // A device that starts is silent. This is not the room.
    const auto bin = static_cast<uint32_t>(std::clamp<float>(std::round(level - kNoSound), 0, static_cast<float>(bins_.size() - 1)));
    const auto n   = static_cast<uint32_t>(samples);
    parts_.push_back({ bin, n });
    bins_[bin] += n;
    total_ += n;
    for (; total_ > window_ && parts_.size() > 1; parts_.pop_front()) {
        bins_[parts_.front().bin] -= parts_.front().samples;
        total_ -= parts_.front().samples;
    }
}
void Loudness::clear() {
    parts_.clear();
    bins_  = {};
    total_ = 0;
}
float Loudness::level_at(size_t sample) const {
    for (size_t bin = 0; bin < bins_.size(); ++bin) {
        if (sample < bins_[bin]) return kNoSound + static_cast<float>(bin);
        sample -= bins_[bin];
    }
    return kNoSound;
}

}  // namespace cex
