#include "decoder.hpp"

#include "gguf.h"
#include "ggml.h"

#define ACCELERATE_NEW_LAPACK
#include <Accelerate/Accelerate.h>

#include <utility>

namespace cex {
namespace {

constexpr int kWorkers = 3;       // Plus the caller. More threads gain nothing on a 2560-row product.
constexpr int kChunkGroups = 80;  // 320 rows
constexpr int kLargest = 4096;    // More than each model has.

int argmax(const float * x, int n, float & peak) {
    vDSP_Length at = 0;
    vDSP_maxvi(x, 1, &peak, &at, static_cast<vDSP_Length>(n));
    return static_cast<int>(at);
}

// NeMo's entropy confidence: 1 - H(p) / ln(n), with H = ln(S) - sum(p * (l - peak)).
float confidence(const float * logits, int n, float peak) {
    float32x4_t sum = vdupq_n_f32(0), weighted = sum;
    int         i = 0;
    for (; i + 4 <= n; i += 4) {
        const float32x4_t d = vsubq_f32(vld1q_f32(logits + i), vdupq_n_f32(peak)), e = exp4(d);
        sum      = vaddq_f32(sum, e);
        weighted = vfmaq_f32(weighted, e, d);
    }
    float s = vaddvq_f32(sum), w = vaddvq_f32(weighted);
    for (; i < n; ++i) {
        const float d = logits[i] - peak, e = std::exp(d);
        s += e;
        w += e * d;
    }
    return 1.0f - (std::log(s) - w / s) / std::log(static_cast<float>(n));
}

// gates = [i, f, g, o]; c' = f * c + i * tanh(g); h' = o * tanh(c').
void lstm_gates(const float * gates, const float * c, int n, float * next_h, float * next_c) {
    for (int k = 0; k < n; k += 4) {
        const float32x4_t i = sigmoid4(vld1q_f32(gates + k)), f = sigmoid4(vld1q_f32(gates + n + k));
        const float32x4_t g = tanh4(vld1q_f32(gates + 2 * n + k)), o = sigmoid4(vld1q_f32(gates + 3 * n + k));
        const float32x4_t v = vfmaq_f32(vmulq_f32(f, vld1q_f32(c + k)), i, g);
        vst1q_f32(next_c + k, v);
        vst1q_f32(next_h + k, vmulq_f32(o, tanh4(v)));
    }
}

}  // namespace

std::unique_ptr<RnntDecoder> RnntDecoder::from_gguf(const std::string & path) {
    const std::unique_ptr<gguf_context, decltype(&gguf_free)> meta(
        gguf_init_from_file(path.c_str(), { .no_alloc = true, .ctx = nullptr }), gguf_free);
    auto file = MappedFile::open(path);
    if (!meta || !file) return nullptr;
    std::unique_ptr<RnntDecoder> d(new RnntDecoder);
    d->file_         = std::move(*file);
    const auto bytes = d->file_.bytes();

    const auto u32 = [&](const char * key) -> int {
        const int64_t k = gguf_find_key(meta.get(), key);
        return k >= 0 && gguf_get_kv_type(meta.get(), k) == GGUF_TYPE_UINT32 ? static_cast<int>(gguf_get_val_u32(meta.get(), k)) : 0;
    };
    const int H = d->hidden_ = u32("stt.parakeet.predictor.hidden");
    const int J = d->joint_ = u32("stt.parakeet.joint.hidden");
    const int V = d->vocab_ = u32("stt.parakeet.predictor.vocab");
    if (u32("stt.parakeet.predictor.n_layers") != kLayers || H <= 0 || H > kLargest || J <= 0 || J > kLargest || V <= 1 || V > 1 << 20 || H % 32 || J % 32) return nullptr;

    // Returns the tensor data if it is Q8_0 with exactly rows * cols values inside the file.
    const auto q8 = [&](const char * name, int rows, int cols) -> const uint8_t * {
        const int64_t t = gguf_find_tensor(meta.get(), name);
        if (t < 0 || gguf_get_tensor_type(meta.get(), t) != GGML_TYPE_Q8_0) return nullptr;
        const size_t want  = static_cast<size_t>(rows) * (cols / 32) * Q8Matrix::kFileBlock;
        const size_t start = gguf_get_data_offset(meta.get()) + gguf_get_tensor_offset(meta.get(), t);
        if (gguf_get_tensor_size(meta.get(), t) != want || start > bytes.size() || want > bytes.size() - start) return nullptr;
        return bytes.data() + start;
    };
    const uint8_t * wx0 = q8("pred.lstm.0.Wx", 4 * H, H), * wh0 = q8("pred.lstm.0.Wh", 4 * H, H);
    const uint8_t * wx1 = q8("pred.lstm.1.Wx", 4 * H, H), * wh1 = q8("pred.lstm.1.Wh", 4 * H, H);
    const uint8_t * pred = q8("joint.pred.weight", J, H), * out = q8("joint.out.weight", V, J);
    d->embed_ = q8("pred.embed.weight", V, H);
    if (!wx0 || !wh0 || !wx1 || !wh1 || !pred || !out || !d->embed_) return nullptr;

    d->wx_[0] = Q8Matrix(wx0, 4 * H, H);
    d->wh_[0] = Q8Matrix(wh0, 4 * H, H);
    d->wx_[1] = Q8Matrix(wx1, 4 * H, H);
    d->wh_[1] = Q8Matrix(wh1, 4 * H, H);
    d->pred_  = Q8Matrix(pred, J, H);
    d->out_   = Q8Matrix(out, V, J);

    for (auto * v : { &d->h_, &d->c_, &d->next_h_, &d->next_c_ }) v->resize(static_cast<size_t>(kLayers) * H);
    d->gates_.resize(4 * H);
    d->pred_proj_.resize(J);
    d->hid_.resize(J);
    d->logits_.resize(d->out_.groups * 4);
    d->qx_.resize(std::max(H, J));
    d->qh_.resize(H);
    d->embed_cached_.resize(V);
    d->embed_cache_.reset(static_cast<float *>(std::calloc(static_cast<size_t>(V) * 4 * H, sizeof(float))));  // Pages fill on use.
    d->team_ = std::make_unique<SpinTeam>(kWorkers);
    return d->embed_cache_ ? std::move(d) : nullptr;
}

void RnntDecoder::predict(const transcribe_parakeet_decoder_weights_view & w, int token) {
    const int     H     = hidden_;
    const int     chunks = (wh_[0].groups + kChunkGroups - 1) / kChunkGroups;
    const float * input = nullptr;
    for (int l = 0; l < kLayers; ++l) {
        const float * h = h_.data() + l * H;
        const float   hs = quantize(h, qh_.data(), H);

        float * cached = l == 0 && token >= 0 ? embed_cache_.get() + static_cast<size_t>(token) * 4 * H : nullptr;
        const bool use_x = l > 0 || (cached && !embed_cached_[token]);
        float      xs    = 0;
        if (l > 0) {
            xs = quantize(input, qx_.data(), H);
        } else if (use_x) {
            alignas(16) float row[kLargest];
            const uint8_t *   src = embed_ + static_cast<size_t>(token) * (H / 32) * Q8Matrix::kFileBlock;
            for (int b = 0; b < H / 32; ++b, src += Q8Matrix::kFileBlock) {
                __fp16 s;
                std::memcpy(&s, src, 2);
                for (int k = 0; k < 32; ++k) row[b * 32 + k] = static_cast<float>(s) * static_cast<int8_t>(src[2 + k]);
            }
            xs = quantize(row, qx_.data(), H);
        }

        team_->run(chunks, [&](uint32_t i) {
            const int first = static_cast<int>(i) * kChunkGroups, last = std::min(first + kChunkGroups, wh_[l].groups);
            const int at = first * 4, n = (last - first) * 4;
            float *   g = gates_.data();
            if (cached) {
                if (use_x) accumulate(wx_[0], qx_.data(), xs, first, last, cached);
                vDSP_vadd(w.lstm_b[0] + at, 1, cached + at, 1, g + at, 1, n);
            } else {
                std::memcpy(g + at, w.lstm_b[l] + at, n * sizeof(float));
                if (use_x) accumulate(wx_[l], qx_.data(), xs, first, last, g);
            }
            accumulate(wh_[l], qh_.data(), hs, first, last, g);
        });
        if (cached) embed_cached_[token] = true;

        lstm_gates(gates_.data(), c_.data() + l * H, H, next_h_.data() + l * H, next_c_.data() + l * H);
        input = next_h_.data() + l * H;
    }
    const float s = quantize(input, qx_.data(), H);
    std::memcpy(pred_proj_.data(), w.joint_pred_b, joint_ * sizeof(float));
    accumulate(pred_, qx_.data(), s, 0, pred_.groups, pred_proj_.data());
}

bool RnntDecoder::multiply(const float * weights, int rows, int cols, const float * x, float * out) {
    auto known = std::ranges::find(unpacked_, weights, &decltype(unpacked_)::value_type::first);
    if (known == unpacked_.end()) {
        const Q8Matrix * const all[] = { &wx_[0], &wx_[1], &wh_[0], &wh_[1], &pred_, &out_ };
        const auto             m     = std::ranges::find_if(all, [&](const Q8Matrix * q) {
            if (q->rows != rows || q->cols != cols) return false;
            for (int c = 0; c < cols; ++c)
                if (q->at(0, c) != weights[c] || q->at(rows - 1, c) != weights[static_cast<size_t>(rows - 1) * cols + c]) return false;
            return true;
        });
        if (m == std::end(all)) return false;
        known = unpacked_.insert(known, { weights, *m });
    }
    if (!awake_) awake_.emplace(*team_);
    const Q8Matrix & m = *known->second;
    const float      s = quantize(x, qx_.data(), cols);
    product_.assign(static_cast<size_t>(m.groups) * 4, 0);
    team_->run((m.groups + kChunkGroups - 1) / kChunkGroups, [&](uint32_t i) {
        const int first = static_cast<int>(i) * kChunkGroups;
        accumulate(m, qx_.data(), s, first, std::min(first + kChunkGroups, m.groups), product_.data());
    });
    std::copy_n(product_.data(), rows, out);
    return true;
}

const float * RnntDecoder::joint(const transcribe_parakeet_decoder_weights_view & w, const float * enc) {
    for (int k = 0; k < joint_; k += 4)
        vst1q_f32(hid_.data() + k, vmaxq_f32(vaddq_f32(vld1q_f32(enc + k), vld1q_f32(pred_proj_.data() + k)), vdupq_n_f32(0)));
    const float s = quantize(hid_.data(), qx_.data(), joint_);
    std::memcpy(logits_.data(), w.joint_out_b, vocab_ * sizeof(float));
    team_->run(4, [&](uint32_t i) {
        const int n = out_.groups;
        accumulate(out_, qx_.data(), s, static_cast<int>(i) * n / 4, static_cast<int>(i + 1) * n / 4, logits_.data());
    });
    return logits_.data();
}

int RnntDecoder::decode(const transcribe_parakeet_decoder_weights_view & w, const float * enc_out, int n_frames,
                        float * io_h, float * io_c, int * io_last_token, int frame_offset,
                        transcribe_parakeet_emitted_token * out, int max_tokens, int * n_out,
                        const transcribe_parakeet_decode_capture * capture) {
    const bool streaming = io_h && io_c && io_last_token;
    if (capture || w.head_kind != 1 || w.activation != 0 || w.pred_hidden != hidden_ || w.pred_n_layers != kLayers ||
        w.joint_h != joint_ || w.joint_n != vocab_ || w.pred_vocab != vocab_ || w.d_enc <= 0 || !w.joint_enc_w ||
        !w.joint_enc_b || !w.joint_pred_b || !w.joint_out_b || !w.lstm_b ||
        std::ranges::contains(std::span(w.lstm_b, kLayers), nullptr) || n_frames <= 0)
        return -1;

    const size_t state = static_cast<size_t>(kLayers) * hidden_ * sizeof(float);
    int          last  = streaming ? *io_last_token : -1;
    if (last >= vocab_) return -1;
    if (streaming) {
        std::memcpy(h_.data(), io_h, state);
        std::memcpy(c_.data(), io_c, state);
    } else {
        std::memset(h_.data(), 0, state);
        std::memset(c_.data(), 0, state);
    }

    // Project all encoder frames at one time; Accelerate uses the matrix unit for this.
    enc_proj_.resize(static_cast<size_t>(n_frames) * joint_);
    cblas_sgemm(CblasRowMajor, CblasNoTrans, CblasTrans, n_frames, joint_, w.d_enc, 1.0f, enc_out, w.d_enc,
                w.joint_enc_w, w.d_enc, 0.0f, enc_proj_.data(), joint_);
    for (int t = 0; t < n_frames; ++t) {
        float * row = enc_proj_.data() + static_cast<size_t>(t) * joint_;
        vDSP_vadd(row, 1, w.joint_enc_b, 1, row, 1, joint_);
    }

    const SpinTeam::Session awake(*team_);
    int                     emitted = 0, symbols = 0;
    bool                    dirty = true;
    for (int step = 0, iter = 0, limit = 16 * n_frames + 1024; step < n_frames && iter < limit; ++iter) {
        if (std::exchange(dirty, false)) predict(w, last);
        const float * logits = joint(w, enc_proj_.data() + static_cast<size_t>(step) * joint_);
        float         peak   = 0;
        const int     token  = argmax(logits, vocab_, peak);
        if (token == w.blank_id) {
            ++step;
            symbols = 0;
            continue;
        }
        if (emitted == max_tokens) return -1;
        out[emitted++] = { token, step + frame_offset, 1, confidence(logits, vocab_, peak) };
        last           = token;
        h_.swap(next_h_);
        c_.swap(next_c_);
        dirty = true;
        if (w.tdt_max_symbols > 0 && ++symbols >= w.tdt_max_symbols) {
            ++step;
            symbols = 0;
        }
    }
    if (streaming) {
        std::memcpy(io_h, h_.data(), state);
        std::memcpy(io_c, c_.data(), state);
        *io_last_token = last;
    }
    *n_out = emitted;
    return 0;
}

}  // namespace cex

// ggml calls this function first for a product on the CPU: each row of `c` is the matrix `a` times a row of `b`. The linker
// binds the reference to this definition, as in cold_start.cpp. The result false selects the code of ggml.
bool llamafile_sgemm(const ggml_compute_params * p, int64_t rows, int64_t vectors, int64_t cols, const void * a, int64_t a_step, const void * b, int64_t b_step, void * c, int64_t c_step, int a_type, int b_type, int) {
    cex::RnntDecoder * const d = cex::RnntDecoder::active_;
    if (!d || p->threads != 1 || a_type != GGML_TYPE_F32 || b_type != GGML_TYPE_F32) return false;
    const auto   m = static_cast<int>(rows), n = static_cast<int>(vectors), k = static_cast<int>(cols);
    const auto * w = static_cast<const float *>(a), * x = static_cast<const float *>(b);
    const auto   out = static_cast<float *>(c);
    if (n != 1 || !d->multiply(w, m, k, x, out))
        cblas_sgemm(CblasRowMajor, CblasNoTrans, CblasTrans, n, m, k, 1, x, static_cast<int>(b_step), w, static_cast<int>(a_step), 0, out, static_cast<int>(c_step));
    return true;
}
