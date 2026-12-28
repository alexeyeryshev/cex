// NeMo log-mel front end for Parakeet: pre-emphasis, 512-point FFT, 128 Slaney bands, per-band normalization.
#pragma once
#include <Accelerate/Accelerate.h>

#include <memory>
#include <span>
#include <vector>

namespace cex {

class MelFrontend {
  public:
    static constexpr int kFft = 512, kWindow = 400, kHop = 160, kBins = kFft / 2 + 1;

    explicit MelFrontend(int n_mels);

    [[nodiscard]] int    bands() const { return n_mels_; }
    [[nodiscard]] static int frames_for(size_t n_samples) { return static_cast<int>(n_samples / kHop) + 1; }

    // Writes [bands, frames] row-major. The samples before and after the clip are zeros. The last frame has no part in the
    // normalization, because the engine deletes it. With `threads`, all cores work. Returns false if the clip is too short.
    bool compute(std::span<const float> pcm, std::span<float> out, bool threads = false) const;

  private:
    struct Band { int first, count, offset; };
    struct FftDeleter { void operator()(OpaqueFFTSetup * s) const { vDSP_destroy_fftsetup(s); } };

    void log_mel(const float * x, int first, int last, int frames, float * out) const;

    int                                         n_mels_;
    std::vector<float>                          window_, weights_;
    std::vector<Band>                           band_;
    std::unique_ptr<OpaqueFFTSetup, FftDeleter> fft_;
};

}  // namespace cex
