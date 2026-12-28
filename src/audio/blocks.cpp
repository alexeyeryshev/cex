#include "blocks.hpp"

#include "file.hpp"

#include <Accelerate/Accelerate.h>
#include <algorithm>
#include <cmath>
#include <numbers>
#include <numeric>

namespace cex {
namespace {

constexpr size_t kBlock = kSampleRate / 50;

// The Bessel function I0, for the Kaiser window.
double bessel0(double x) {
    double sum = 1, term = 1;
    for (int k = 1; term > sum * 1e-12; ++k) term *= (x / (2 * k)) * (x / (2 * k)), sum += term;
    return sum;
}

}  // namespace

Resampler::Resampler(double rate) {
    // Real devices have rates such as 44,100 and 48,000. Another rate rounds to 100 Hz, so the filter stays small.
    auto hz = std::max<size_t>(static_cast<size_t>(std::llround(rate)), 1'000);
    if (std::gcd(hz, size_t(kSampleRate)) < 25) hz = (hz + 50) / 100 * 100;
    const size_t divisor = std::gcd(hz, size_t(kSampleRate));
    up_                  = kSampleRate / divisor;
    down_                = hz / divisor;
    if (up_ == down_) return;
    // 16 zero crossings on each side and a Kaiser window: 80 dB less above 8.7 kHz, and no loss below 6.5 kHz.
    constexpr double kCrossings = 16, kBeta = 8;
    const double     cutoff = 0.95 * std::min(1.0, static_cast<double>(up_) / static_cast<double>(down_));
    const auto       half   = static_cast<size_t>(std::ceil(kCrossings / cutoff));
    taps_                   = 2 * half;
    filter_.resize(up_ * taps_);
    for (size_t phase = 0; phase < up_; ++phase) {
        const std::span<float> row(filter_.data() + phase * taps_, taps_);
        double                 sum = 0;
        for (size_t i = 0; i < taps_; ++i) {
            const double t = static_cast<double>(i) - static_cast<double>(half - 1) - static_cast<double>(phase) / static_cast<double>(up_);
            const double x = std::numbers::pi * cutoff * t, edge = t / static_cast<double>(half);
            const double v = std::abs(edge) >= 1 ? 0 : (x == 0 ? 1 : std::sin(x) / x) * bessel0(kBeta * std::sqrt(1 - edge * edge));
            row[i]         = static_cast<float>(v);
            sum += v;
        }
        for (float & v : row) v = static_cast<float>(v / sum);
    }
    waiting_.assign(half - 1, 0);  // Silence before the first sample, so the output starts with the input.
}
std::vector<float> Resampler::add(std::span<const float> in) {
    if (up_ == down_) return { in.begin(), in.end() };
    waiting_.append_range(in);
    std::vector<float> out;
    out.reserve(in.size() * up_ / down_ + 1);
    for (; at_ / up_ + taps_ <= waiting_.size(); at_ += down_) {
        const float * const row = filter_.data() + at_ % up_ * taps_;
        vDSP_dotpr(waiting_.data() + at_ / up_, 1, row, 1, &out.emplace_back(), taps_);
    }
    const size_t used = std::min(at_ / up_, waiting_.size());
    waiting_.erase(waiting_.begin(), waiting_.begin() + static_cast<ptrdiff_t>(used));
    at_ -= used * up_;
    return out;
}

namespace {
// Moves `value` to `to`. After `span` samples the distance is about one third.
void follow(float & value, float to, size_t samples, float span) {
    const auto n = static_cast<float>(samples);
    value += (to - value) * n / (span + n);
}
constexpr float kRoomSpan = 2'560, kLoudestRoom = 0.012f;
}  // namespace

void VoiceGate::learn(float rms, size_t samples) { follow(room_, std::clamp(rms, 0.f, kLoudestRoom), samples, kRoomSpan); }
VoiceGate::Flags VoiceGate::add(float rms, size_t samples) {
    if (rms < 1e-6f) return {};  // Digital silence is not a room.
    Flags f;
    f.speech = rms > std::max({ 2.4f * room_, 0.007f, voice_ > 0.015f ? 0.2f * voice_ : 0.f });
    f.quiet  = !f.speech && rms <= std::max(1.55f * room_, 0.0045f);
    if (f.speech) follow(voice_, rms, samples, rms > voice_ ? 800 : 6'400);
    else if (f.quiet) learn(rms, samples);
    return f;
}

void BlockMaker::add(std::span<const float> samples, const Fn<void(const AudioBlock &)> & block) {
    const auto   pcm   = resampler_.add(samples);
    const size_t parts = (pcm.size() + kBlock - 1) / kBlock;
    for (size_t i = 0; i < parts; ++i) {
        const auto part = [&](std::span<const float> all) { return all.subspan(all.size() * i / parts, all.size() * (i + 1) / parts - all.size() * i / parts); };
        const auto now  = part(pcm);
        const auto [peak, rms]     = level_of(now);
        const auto [speech, quiet] = gate_.add(rms, now.size());
        block({ .pcm = now, .peak = peak, .rms = rms, .speech = speech, .quiet = quiet, .original = part(samples), .original_rate = rate_ });
    }
}

}  // namespace cex
