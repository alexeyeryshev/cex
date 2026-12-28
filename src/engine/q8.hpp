// Matrix-vector products directly on GGUF Q8_0 weights (32 int8 values and one f16 scale per block).
//
// The decoder's weights are already Q8_0 in the model file. Requantizing them would lose accuracy and
// expanding them to f32 would read four times more memory, so `Q8Matrix` only interleaves them:
// four rows per group, and for each block column 4 x 32 weights and four f32 scales.
#pragma once
#include <arm_neon.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>

namespace cex {

struct Q8Matrix {
    static constexpr int kBlock = 32, kRows = 4, kFileBlock = 34;

    int rows = 0, cols = 0, groups = 0, blocks = 0;
    std::unique_ptr<int8_t[]>  weights;  // [groups][blocks][kRows][kBlock]
    std::unique_ptr<float[]>   scales;   // [groups][blocks][kRows]

    Q8Matrix() = default;
    Q8Matrix(const uint8_t * file, int rows_, int cols_)
        : rows(rows_), cols(cols_), groups((rows_ + kRows - 1) / kRows), blocks(cols_ / kBlock),
          weights(std::make_unique_for_overwrite<int8_t[]>(static_cast<size_t>(groups) * blocks * kRows * kBlock)),
          scales(std::make_unique_for_overwrite<float[]>(static_cast<size_t>(groups) * blocks * kRows)) {
        for (int g = 0; g < groups; ++g) {
            for (int b = 0; b < blocks; ++b) {
                int8_t * w = weights.get() + (static_cast<size_t>(g) * blocks + b) * kRows * kBlock;
                float *  s = scales.get() + (static_cast<size_t>(g) * blocks + b) * kRows;
                for (int r = 0; r < kRows; ++r) {
                    if (const int row = g * kRows + r; row < rows) {
                        const uint8_t * src = file + (static_cast<size_t>(row) * blocks + b) * kFileBlock;
                        __fp16          scale;
                        std::memcpy(&scale, src, 2);
                        s[r] = scale;
                        std::memcpy(w + r * kBlock, src + 2, kBlock);
                    } else {
                        s[r] = 0;
                        std::memset(w + r * kBlock, 0, kBlock);
                    }
                }
            }
        }
    }

    [[nodiscard]] float at(int row, int col) const {
        const size_t block = static_cast<size_t>(row / kRows) * blocks + col / kBlock;
        return scales[block * kRows + row % kRows] * weights[(block * kRows + row % kRows) * kBlock + col % kBlock];
    }
};

// Symmetric int8 quantization of `n` floats (a multiple of 16). Returns the scale.
inline float quantize(const float * x, int8_t * q, int n) {
    float32x4_t m = vdupq_n_f32(0);
    for (int i = 0; i < n; i += 4) m = vmaxq_f32(m, vabsq_f32(vld1q_f32(x + i)));
    const float peak = vmaxvq_f32(m);
    if (!(peak > 0) || !std::isfinite(peak)) {
        std::memset(q, 0, n);
        return 0;
    }
    const float inv = 127.0f / peak;
    for (int i = 0; i < n; i += 16) {
        const int32x4_t a = vcvtnq_s32_f32(vmulq_n_f32(vld1q_f32(x + i), inv));
        const int32x4_t b = vcvtnq_s32_f32(vmulq_n_f32(vld1q_f32(x + i + 4), inv));
        const int32x4_t c = vcvtnq_s32_f32(vmulq_n_f32(vld1q_f32(x + i + 8), inv));
        const int32x4_t d = vcvtnq_s32_f32(vmulq_n_f32(vld1q_f32(x + i + 12), inv));
        vst1q_s8(q + i, vqmovn_high_s16(vqmovn_s16(vqmovn_high_s32(vqmovn_s32(a), b)), vqmovn_high_s32(vqmovn_s32(c), d)));
    }
    return peak / 127.0f;
}

// y[row] += x_scale * (W x)[row] for the row groups [first, last). `y` holds groups * 4 values.
inline void accumulate(const Q8Matrix & m, const int8_t * x, float x_scale, int first, int last, float * y) {
    const auto dot = [](const int8_t * w, int8x16_t x0, int8x16_t x1) {
        const auto row = [&](int r) {
            return vdotq_s32(vdotq_s32(vdupq_n_s32(0), vld1q_s8(w + r * 32), x0), vld1q_s8(w + r * 32 + 16), x1);
        };
        return vcvtq_f32_s32(vpaddq_s32(vpaddq_s32(row(0), row(1)), vpaddq_s32(row(2), row(3))));
    };
    const size_t stride = static_cast<size_t>(m.blocks) * Q8Matrix::kRows;
    int          g      = first;
    for (; g + 1 < last; g += 2) {  // Two groups together hide the latency of the float accumulate.
        const int8_t * w0 = m.weights.get() + g * stride * 32, * w1 = w0 + stride * 32;
        const float *  s0 = m.scales.get() + g * stride, * s1 = s0 + stride;
        float32x4_t    a0 = vdupq_n_f32(0), a1 = a0;
        for (int b = 0; b < m.blocks; ++b, w0 += 128, w1 += 128, s0 += 4, s1 += 4) {
            const int8x16_t x0 = vld1q_s8(x + b * 32), x1 = vld1q_s8(x + b * 32 + 16);
            a0 = vfmaq_f32(a0, dot(w0, x0, x1), vld1q_f32(s0));
            a1 = vfmaq_f32(a1, dot(w1, x0, x1), vld1q_f32(s1));
        }
        vst1q_f32(y + g * 4, vfmaq_n_f32(vld1q_f32(y + g * 4), a0, x_scale));
        vst1q_f32(y + g * 4 + 4, vfmaq_n_f32(vld1q_f32(y + g * 4 + 4), a1, x_scale));
    }
    for (; g < last; ++g) {
        const int8_t * w = m.weights.get() + g * stride * 32;
        const float *  s = m.scales.get() + g * stride;
        float32x4_t    a = vdupq_n_f32(0);
        for (int b = 0; b < m.blocks; ++b, w += 128, s += 4)
            a = vfmaq_f32(a, dot(w, vld1q_s8(x + b * 32), vld1q_s8(x + b * 32 + 16)), vld1q_f32(s));
        vst1q_f32(y + g * 4, vfmaq_n_f32(vld1q_f32(y + g * 4), a, x_scale));
    }
}

// exp(x) for x in [-87, 88]: range reduction to [-ln2/2, ln2/2] and a degree-6 polynomial.
inline float32x4_t exp4(float32x4_t x) {
    x                   = vminq_f32(vmaxq_f32(x, vdupq_n_f32(-87.0f)), vdupq_n_f32(88.0f));
    const float32x4_t n = vrndnq_f32(vmulq_n_f32(x, 1.44269504088896341f));
    float32x4_t       r = vfmsq_n_f32(x, n, 0.693145751953125f);
    r                   = vfmsq_n_f32(r, n, 1.42860682030941723e-6f);
    float32x4_t p       = vdupq_n_f32(1.0f / 720);
    p                   = vfmaq_f32(vdupq_n_f32(1.0f / 120), p, r);
    p                   = vfmaq_f32(vdupq_n_f32(1.0f / 24), p, r);
    p                   = vfmaq_f32(vdupq_n_f32(1.0f / 6), p, r);
    p                   = vfmaq_f32(vdupq_n_f32(0.5f), p, r);
    p                   = vfmaq_f32(vdupq_n_f32(1.0f), p, r);
    p                   = vfmaq_f32(vdupq_n_f32(1.0f), p, r);
    return vreinterpretq_f32_s32(vaddq_s32(vreinterpretq_s32_f32(p), vshlq_n_s32(vcvtq_s32_f32(n), 23)));
}
inline float32x4_t sigmoid4(float32x4_t x) {
    const float32x4_t one = vdupq_n_f32(1.0f);
    return vdivq_f32(one, vaddq_f32(one, exp4(vnegq_f32(x))));
}
inline float32x4_t tanh4(float32x4_t x) {  // 1 - 2 / (exp(2x) + 1); absolute error below 2e-7.
    const float32x4_t one = vdupq_n_f32(1.0f);
    return vsubq_f32(one, vdivq_f32(vdupq_n_f32(2.0f), vaddq_f32(exp4(vaddq_f32(x, x)), one)));
}

}  // namespace cex
