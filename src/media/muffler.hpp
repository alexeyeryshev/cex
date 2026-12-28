// The filter of the option "muffle": other audio dives under water, and comes back clear. For the audio thread: no locks, no
// memory, and no calls to macOS.
#pragma once
#include <CoreAudioTypes/CoreAudioTypes.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>
#include <numbers>
#include <optional>
#include <ranges>
#include <simd/simd.h>
#include <span>

namespace cex {

using Frame = simd_float2;  // Left and right.

// The state-variable filter of Andrew Simper. It stays stable while the frequency moves fast, which a biquad does not.
class LowPass {
  public:
    void tune(double rate, double hz, double q) {
        const double g = std::tan(std::numbers::pi * hz / rate), a = 1 / (1 + g * (g + 1 / q));
        a1_ = float(a), a2_ = float(g * a), a3_ = float(g * g * a);
    }
    Frame operator()(Frame x) {
        const Frame d = x - s2_, band = a1_ * s1_ + a2_ * d, low = s2_ + a2_ * s1_ + a3_ * d;
        s1_ = 2 * band - s1_, s2_ = 2 * low - s2_;
        return low;
    }

  private:
    float a1_ = 0, a2_ = 0, a3_ = 0;
    Frame s1_{}, s2_{};
};

class Muffler {
  public:
    static constexpr size_t kBlock = 32;  // Frames with the same frequency of the filter.

    explicit Muffler(double rate) : rate_(rate), wait_(0.045 * rate), clear_(0.018 * rate) {}

    // Filters at most `kBlock` frames in place.
    void run(std::span<Frame> audio, bool on) {
        const double n = double(audio.size());
        for (auto & x : audio) x = simd_select(simd_float2{}, x, simd_abs(x) < INFINITY);
        // The first buffers of a tap are silent. The dive starts from clear sound, so it waits for the first signal.
        if (on && wait_ > 0) wait_ = std::ranges::any_of(audio, [](Frame x) { return simd_reduce_max(simd_abs(x)) > 1e-5f; }) ? 0 : wait_ - n;
        const bool dive = on && wait_ <= 0 && (clear_ -= n) <= 0;
        const auto step = float(dive ? 1 / (0.320 * rate_) : -1 / (0.280 * rate_));

        const double w = smooth(depth_), top = std::min(0.44 * rate_, 19'000.0);
        wave_ = std::fmod(wave_ + 2 * std::numbers::pi * 0.35 * n / rate_, 2 * std::numbers::pi);  // The water moves slowly.
        const double hz = std::max(160.0, top * std::pow(340 / top, w) + 32 * w * std::sin(wave_));
        first_.tune(rate_, hz, 0.707 + 0.143 * w);
        second_.tune(rate_, hz, 0.707);

        for (auto & x : audio) {
            depth_            = std::clamp(depth_ + step, 0.f, 1.f);
            const float depth = smooth(depth_), other = 0.24f * depth;
            const Frame low   = second_(first_(x));
            x                 = simd_mix(x, low * (1 - other) + low.yx * other, Frame(std::min(1.f, depth_ * 20))) * (1 - 0.62f * depth);
        }
    }
    [[nodiscard]] bool clear() const { return depth_ == 0; }

  private:
    template <class T> static T smooth(T x) { return x * x * (3 - 2 * x); }
    double  rate_, wait_, clear_, wave_ = 0;
    float   depth_ = 0;  // 0: clear, 1: under water.
    LowPass first_, second_;
};

// The input buffers of the device that Cex makes. The first ones belong to the output device, for example the microphone of
// a headset. Cex turns them off, so they have no data. The buffers of the tap follow.
struct TapBuffers {
    size_t first = 0, count = 0;  // The first buffer of the tap, and the number of all buffers.
    bool   operator==(const TapBuffers &) const = default;
};
// The tap has two channels, in one buffer or in two.
bool is_tap(auto && channels) { return std::ranges::fold_left(channels, 0u, std::plus{}) == 2; }
// Both lists have the number of channels of each input buffer: of the output device, and of our device.
inline std::optional<TapBuffers> find_tap(std::span<const UInt32> output, std::span<const UInt32> ours) {
    if (!std::ranges::starts_with(ours, output) || !is_tap(ours.subspan(output.size()))) return {};
    return TapBuffers{ output.size(), ours.size() };
}

// Two channels: one buffer with both, or two buffers. A mono device has the same samples for both.
struct Stereo {
    float *left, *right;
    size_t step, frames;
};
inline std::optional<Stereo> stereo(const AudioBufferList & list, size_t first) {
    if (list.mNumberBuffers <= first) return {};
    const auto frames = [](const AudioBuffer & b) { return b.mDataByteSize / sizeof(float) / std::max(1u, b.mNumberChannels); };
    const auto &a = list.mBuffers[first], &b = list.mBuffers[list.mNumberBuffers > first + 1 ? first + 1 : first];
    auto *     left = static_cast<float *>(a.mData), *right = static_cast<float *>(b.mData);
    if (!left || !right) return {};
    if (a.mNumberChannels >= 2) return Stereo{ left, left + 1, a.mNumberChannels, frames(a) };
    return Stereo{ left, right, 1, std::min(frames(a), frames(b)) };
}

// One call of the audio thread: the audio of the tap goes through the filter to the output device.
inline void muffle(const AudioBufferList & in, const TapBuffers & tap, AudioBufferList & out, Muffler & muffler, bool on) {
    for (const auto & b : std::span(out.mBuffers, out.mNumberBuffers))
        if (b.mData) std::memset(b.mData, 0, b.mDataByteSize);
    // The inputs of a headset can change at any time. The microphone must never go to the speaker, so silence is better.
    const std::span inputs(in.mBuffers, in.mNumberBuffers);
    if (inputs.size() != tap.count || std::ranges::any_of(inputs.first(tap.first), [](const AudioBuffer & b) { return b.mData != nullptr; })) return;
    if (!is_tap(inputs.subspan(tap.first) | std::views::transform(&AudioBuffer::mNumberChannels))) return;
    const auto from = stereo(in, tap.first), to = stereo(out, 0);
    if (!from || !to) return;

    Frame block[Muffler::kBlock];
    for (size_t at = 0, frames = std::min(from->frames, to->frames); at < frames; at += Muffler::kBlock) {
        const std::span audio(block, std::min(frames - at, Muffler::kBlock));
        for (size_t i = 0; i < audio.size(); ++i) audio[i] = { from->left[(at + i) * from->step], from->right[(at + i) * from->step] };
        muffler.run(audio, on);
        if (to->left == to->right)
            for (auto & x : audio) x = Frame((x.x + x.y) / 2);
        for (size_t i = 0; i < audio.size(); ++i) to->left[(at + i) * to->step] = audio[i].x, to->right[(at + i) * to->step] = audio[i].y;
    }
}

}  // namespace cex
