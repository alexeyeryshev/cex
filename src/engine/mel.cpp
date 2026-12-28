#include "mel.hpp"

#include <dispatch/dispatch.h>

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

// Calls job(first, last) for parts of [0, count), on this thread or on all cores.
template <class Job> void in_parts(int count, int part, bool threads, const Job & job) {
    if (!threads || count <= part) return job(0, count);
    const struct Work { const Job & job; int count, part; } work{ job, count, part };
    dispatch_apply_f(static_cast<size_t>((count + part - 1) / part), DISPATCH_APPLY_AUTO, const_cast<Work *>(&work), [](void * c, size_t i) {
        const auto & w     = *static_cast<const Work *>(c);
        const int    first = static_cast<int>(i) * w.part;
        w.job(first, std::min(first + w.part, w.count));
    });
}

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
        const double norm = 0.25 * 2.0 / (hz[m + 2] - hz[m]);  // vDSP's real FFT returns twice the DFT, so power is 4 times too large.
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

// The bands of the frames [first, last). It works on blocks of frames in which each FFT bin is a row, so all loops are SIMD loops
// over rows: the FFTs, the power, and the sums of the bands.
void MelFrontend::log_mel(const float * x, int first, int last, int frames, float * out) const {
    constexpr int     kBlock = 32, kHalf = kFft / 2;
    alignas(64) float windowed[kFft], re[kHalf][kBlock]{}, im[kHalf][kBlock]{}, power[kBins][kBlock];
    for (int t = first; t < last; t += kBlock) {
        const int n = std::min(kBlock, last - t);
        for (int i = 0; i < n; ++i) {
            const DSPSplitComplex column{ &re[0][i], &im[0][i] };
            vDSP_vmul(x + (t + i) * kHop, 1, window_.data(), 1, windowed, 1, kFft);
            vDSP_ctoz(reinterpret_cast<const DSPComplex *>(windowed), 2, &column, kBlock, kHalf);
        }
        const DSPSplitComplex all{ re[0], im[0] };
        vDSP_fftm_zrip(fft_.get(), &all, kBlock, 1, 9, static_cast<vDSP_Length>(n), FFT_FORWARD);
        for (int i = 0; i < kBlock; ++i) power[0][i] = re[0][i] * re[0][i], power[kHalf][i] = im[0][i] * im[0][i];  // The Nyquist bin is in im[0].
        for (int k = 1; k < kHalf; ++k)
            for (int i = 0; i < kBlock; ++i) power[k][i] = re[k][i] * re[k][i] + im[k][i] * im[k][i];
        for (int m = 0; m < n_mels_; ++m) {
            const Band & b = band_[m];
            float        sum[kBlock];
            std::ranges::fill(sum, kLogGuard);
            for (int k = 0; k < b.count; ++k)
                for (int i = 0; i < kBlock; ++i) sum[i] += weights_[b.offset + k] * power[b.first + k][i];
            vvlogf(out + static_cast<size_t>(m) * frames + t, sum, &n);
        }
    }
}

bool MelFrontend::compute(std::span<const float> pcm, std::span<float> out, bool threads) const {
    const auto n      = static_cast<int>(pcm.size());
    const int  frames = frames_for(pcm.size()), valid = n / kHop;
    if (valid < 2 || out.size() < static_cast<size_t>(frames) * n_mels_) return false;

    std::vector<float> x(static_cast<size_t>(n) + kFft);
    float *            body        = x.data() + kFft / 2;
    constexpr float    minus_alpha = -0.97f;
    body[0] = pcm[0];
    vDSP_vsma(pcm.data(), 1, &minus_alpha, pcm.data() + 1, 1, body + 1, 1, n - 1);

    in_parts(frames, 256, threads, [&](int first, int last) { log_mel(x.data(), first, last, frames, out.data()); });
    in_parts(n_mels_, frames < 1'000 ? n_mels_ : 32, threads, [&](int first, int last) {
        for (int m = first; m < last; ++m) {
            float * row = out.data() + static_cast<size_t>(m) * frames;
            double  ref = row[0], sum = 0, squares = 0;
            for (int t = 0; t < valid; ++t) {
#pragma clang fp reassociate(on)
                const double d = row[t] - ref;
                sum += d;
                squares += d * d;
            }
            const double variance = std::max(0.0, (squares - sum * sum / valid) / (valid - 1));
            const auto   scale    = static_cast<float>(1.0 / (std::sqrt(variance) + kNormEps));
            const auto   center   = static_cast<float>(ref + sum / valid);
            for (int t = 0; t < frames; ++t) row[t] = (row[t] - center) * scale;  // Subtract first: silence must give 0.
        }
    });
    return true;
}

}  // namespace cex
