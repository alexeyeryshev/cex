#include "movie_format.hpp"

#include <algorithm>
#include <cmath>

namespace cex::rec {
namespace {

constexpr double kMaxSide = 16384, kMinSide = 36;

int even(double v, double least, double most) { return static_cast<int>(std::clamp(std::floor(v / 2) * 2, least, most)); }

}  // namespace

Pixels fit_size(Pixels source, int max_height) {
    if (source.w <= 0 || source.h <= 0) return {};
    const bool   limited = max_height > 0;
    const double w = source.w, h = source.h, most = limited ? std::clamp<double>(max_height & ~1, 1, kMaxSide) : kMaxSide, least = std::min(most, kMinSide);
    double       scale = limited ? std::min(1.0, most / h) : 1;
    if (const double side = std::min(w, h) * scale; side < least) scale *= least / side;
    if (limited) scale = std::min(scale, most / h);
    return { even(w * scale, least, kMaxSide), even(h * scale, least, most) };
}

Pixels playable_size(Pixels size, VideoCodec codec) {
    const bool   hevc = codec == VideoCodec::hevc, wide = size.w >= size.h;
    const int    longer = hevc ? 8192 : 3840, shorter = hevc ? 4320 : 2160;
    const Pixels most = wide ? Pixels{ longer, shorter } : Pixels{ shorter, longer };
    // H.264 level 5.2 has a limit for the area, so sizes such as 4096 × 2304 are fine.
    if (hevc ? size.w <= most.w && size.h <= most.h : std::max(size.w, size.h) <= 4096 && int64_t{ size.w } * size.h <= 4096 * 2304) return size;
    const double scale = std::min(static_cast<double>(most.w) / size.w, static_cast<double>(most.h) / size.h);
    return { even(std::round(size.w * scale), 2, most.w), even(std::round(size.h * scale), 2, most.h) };
}

int bit_rate(Pixels size, int frame_rate, VideoCodec codec, double quality) {
    return static_cast<int>(std::clamp(1.0 * size.w * size.h * frame_rate * (codec == VideoCodec::hevc ? 0.10 : 0.16) * quality, 2e6, 40e6));
}

bool Pauses::contains(Nanos t) const {
    return std::ranges::any_of(gaps_, [&](const Gap & g) { return t >= g.from && t < g.to; });
}
Nanos Pauses::movie_time(Nanos t) const {
    Nanos out = t;
    for (const Gap & g : gaps_) out -= std::clamp(t, g.from, g.to) - g.from;
    return out;
}

}  // namespace cex::rec
