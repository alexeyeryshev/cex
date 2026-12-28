#include "synth.hpp"

#include "../base/files.hpp"
#include "../base/paths.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <numbers>
#include <ranges>

namespace cex {
namespace {

constexpr double kTau = 2 * std::numbers::pi;

double hann(double u) { return 0.5 * (1 - std::cos(kTau * u)); }
// Soft ends, so that nobody hears a click.
double soft_ends(double u) { return u < 0.08 ? hann(u / 0.16) : u > 0.85 ? hann((1 - u) / 0.3) : 1; }

// A tone that glides from one pitch to another.
struct Tone {
    double ms, from, to;
};
double line(const Tone & t, double u) { return t.from + (t.to - t.from) * u; }
double curve(const Tone & t, double u) { return t.from * std::pow(t.to / t.from, u); }

// `wave` gets the position from 0 to 1 and the phase of the tone.
Clip render(const Tone & tone, double (*pitch)(const Tone &, double), auto && wave) {
    Clip         out(size_t(kClipRate * tone.ms / 1000));
    const double last  = double(out.size() - 1);
    double       phase = 0, sum = 0;
    for (size_t i = 0; i < out.size(); ++i) {
        const double u = double(i) / last;
        phase += kTau * pitch(tone, u) / kClipRate;
        const double v = std::clamp(wave(u, phase), -0.95, 0.95);
        out[i]         = float(v);
        sum += v;
    }
    // Without the mean and with silent ends, the speaker does not click.
    const double mean = sum / double(out.size());
    for (size_t i = 0; i < out.size(); ++i) out[i] -= float(mean * hann(double(i) / last));
    out.front() = out.back() = 0;
    return out;
}

// The files are 48 kHz mono with 16 bits and a header of 44 bytes. A test checks this.
Clip load(std::string_view folder, Cue cue) {
    const auto name = cue == Cue::start ? "start" : cue == Cue::stop ? "stop" : cue == Cue::error ? "error" : "cancel";
    const auto file = MappedFile::open(resource_path(std::format("sounds/{}/{}.wav", folder, name)));
    if (!file || file->bytes().size() < 44) return cue == Cue::error ? load(folder, Cue::cancel) : Clip();
    std::vector<int16_t> pcm((file->bytes().size() - 44) / 2);
    std::memcpy(pcm.data(), file->bytes().data() + 44, pcm.size() * 2);
    // These files are louder than the formulas.
    return std::ranges::to<Clip>(pcm | std::views::transform([](int16_t v) { return float(v) * (0.72f / 32768); }));
}

}  // namespace

Clip cue_clip(Sound style, Cue cue) {
    using std::sin, std::exp;
    if (cue == Cue::done) return {};
    const int k = cue == Cue::start ? 0 : cue == Cue::stop ? 1 : 2;
    switch (style) {
        case Sound::taptic: {
            constexpr Tone kTones[] = { { 13, 185, 265 }, { 11, 210, 135 }, { 17, 155, 105 } };
            return render(kTones[k], line, [click = 0.0](double u, double p) mutable {
                click += kTau * 1650 / kClipRate;
                return 0.20 * soft_ends(u) * (sin(p) * exp(-7 * u) + 0.28 * sin(click) * exp(-18 * u));
            });
        }
        case Sound::felt: {
            constexpr Tone kTones[] = { { 19, 255, 175 }, { 17, 195, 132 }, { 24, 160, 110 } };
            return render(kTones[k], line, [](double u, double p) { return 0.17 * soft_ends(u) * exp(-4.8 * u) * (sin(p) + 0.16 * sin(2 * p)); });
        }
        case Sound::drop: {
            constexpr Tone kTones[] = { { 24, 460, 820 }, { 21, 540, 385 }, { 28, 420, 290 } };
            return render(kTones[k], curve, [](double u, double p) { return 0.14 * hann(u) * exp(-3.4 * u) * sin(p); });
        }
        case Sound::whisper: {
            constexpr Tone kTones[] = { { 18, 360, 460 }, { 16, 340, 260 }, { 22, 290, 210 } };
            return render(kTones[k], line, [air = 0.0, random = 0x9e37'79b9'7f4a'7c15ull](double u, double p) mutable {
                random ^= random << 13, random ^= random >> 7, random ^= random << 17;
                air = 0.86 * air + 0.14 * (double(random >> 33) * 0x1p-30 - 1);
                return 0.11 * hann(u) * exp(-3 * u) * (0.75 * sin(p) + 0.45 * air);
            });
        }
        case Sound::subtle: {
            constexpr Tone   kTones[] = { { 38, 540, 810 }, { 34, 680, 480 }, { 46, 410, 260 } };
            constexpr double kOvertone[] = { 0.22, 0.18, 0.15 }, kGain[] = { 0.18, 0.16, 0.18 };
            return render(kTones[k], line, [k](double u, double p) { return kGain[k] * hann(u) * exp(-2.2 * u) * (sin(p) + kOvertone[k] * sin(2 * p)); });
        }
        case Sound::kalimba: return load("signature", cue);
        case Sound::off: return {};
        default: return load(name_of(style), cue);
    }
}

}  // namespace cex
