#include "mel.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace cex {
namespace {

constexpr double kFsp = 200.0 / 3.0, kMinLogHz = 1000.0, kMinLogMel = kMinLogHz / kFsp;
constexpr float  kLogGuard = 0x1p-24f;
constexpr double kNormEps  = 1e-5;
const double     kLogStep  = std::log(6.4) / 27.0;

double hz_to_mel(double hz) { return hz < kMinLogHz ? hz / kFsp : kMinLogMel + std::log(hz / kMinLogHz) / kLogStep; }
double mel_to_hz(double mel) { return mel < kMinLogMel ? mel * kFsp : kMinLogHz * std::exp(kLogStep * (mel - kMinLogMel)); }

}  // namespace

MelFrontend::MelFrontend(int n_mels) : n_mels_(n_mels), window_(kFft, 0.0f), fft_(vDSP_create_fftsetup(9, kFFTRadix2)) {
    for (int k = 0; k < kWindow; ++k)  // Symmetric Hann, centered in the FFT frame.
        window_[(kFft - kWindow) / 2 + k] =
            static_cast<float>(0.5 - 0.5 * std::cos(2.0 * std::numbers::pi * k / (kWindow - 1)));

    std::vector<double> hz(n_mels + 2);
    const double        top = hz_to_mel(8000.0);
    for (int m = 0; m < n_mels + 2; ++m) hz[m] = mel_to_hz(top * m / (n_mels + 1));
    for (int m = 0; m < n_mels; ++m) {
        Band         band{ kBins, 0, static_cast<int>(weights_.size()) };
        const double norm = 2.0 / (hz[m + 2] - hz[m]);
        for (int k = 0; k < kBins; ++k) {
            const double f = 16000.0 * k / kFft;
            const double w = std::min((f - hz[m]) / (hz[m + 1] - hz[m]), (hz[m + 2] - f) / (hz[m + 2] - hz[m + 1]));
            if (const auto v = static_cast<float>(std::max(0.0, w) * norm); v != 0.0f) {
                band.first = std::min(band.first, k);
                weights_.push_back(v);
                ++band.count;
            }
        }
        band_.push_back(band);
    }
}

bool MelFrontend::compute(std::span<const float> pcm, std::span<float> out) const {
    constexpr int pad = kFft / 2, half = kFft / 2;
    const auto    n      = static_cast<int>(pcm.size());
    const int     frames = frames_for(pcm.size());
    if (n < pad + 1 || frames < 2 || out.size() < static_cast<size_t>(frames) * n_mels_) return false;

    // Pre-emphasis, then reflect both edges.
    std::vector<float> x(n + 2 * pad);
    float *            body = x.data() + pad;
    body[0]                 = pcm[0];
    constexpr float minus_alpha = -0.97f;
    vDSP_vsma(pcm.data(), 1, &minus_alpha, pcm.data() + 1, 1, body + 1, 1, n - 1);
    for (int i = 0; i < pad; ++i) {
        x[i]             = body[pad - i];
        body[n + i]      = body[n - 2 - i];
    }

    std::vector<float>           bands(static_cast<size_t>(frames) * n_mels_);
    alignas(64) float            windowed[kFft], re[half], im[half], power[kBins];
    DSPSplitComplex              z{ re, im };
    for (int t = 0; t < frames; ++t) {
        vDSP_vmul(x.data() + t * kHop, 1, window_.data(), 1, windowed, 1, kFft);
        vDSP_ctoz(reinterpret_cast<const DSPComplex *>(windowed), 2, &z, 1, half);
        vDSP_fft_zrip(fft_.get(), &z, 1, 9, FFT_FORWARD);
        const float dc = re[0], nyquist = im[0];  // vDSP packs the Nyquist bin into im[0].
        vDSP_zvmags(&z, 1, power, 1, half);
        power[0]    = dc * dc;
        power[half] = nyquist * nyquist;
        float * row = bands.data() + static_cast<size_t>(t) * n_mels_;
        for (int m = 0; m < n_mels_; ++m) {
            const Band & b   = band_[m];
            float        sum = 0;
            for (int k = 0; k < b.count; ++k) sum += weights_[b.offset + k] * power[b.first + k];
            row[m] = sum;
        }
    }

    const int       total = frames * n_mels_;
    constexpr float quarter = 0.25f;  // vDSP's real FFT returns twice the DFT, so power is 4 times too large.
    vDSP_vsmsa(bands.data(), 1, &quarter, &kLogGuard, bands.data(), 1, total);
    vvlogf(bands.data(), bands.data(), &total);
    vDSP_mtrans(bands.data(), 1, out.data(), 1, n_mels_, frames);

    for (int m = 0; m < n_mels_; ++m) {
        float * row = out.data() + static_cast<size_t>(m) * frames;
        double  ref = row[0], sum = 0, squares = 0;
        for (int t = 0; t < frames; ++t) {
#pragma clang fp reassociate(on)
            const double d = row[t] - ref;
            sum += d;
            squares += d * d;
        }
        const double mean     = sum / frames;
        const double variance = std::max(0.0, (squares - sum * mean) / (frames - 1));
        const auto   scale    = static_cast<float>(1.0 / (std::sqrt(variance) + kNormEps));
        const auto   center   = static_cast<float>(ref + mean);
        for (int t = 0; t < frames; ++t) row[t] = (row[t] - center) * scale;  // Subtract first: silence must give 0.
    }
    return true;
}

}  // namespace cex
