// Greedy RNN-T decoder for Parakeet on Q8_0 weights.
#pragma once
#include "../base/files.hpp"
#include "q8.hpp"
#include "spin_team.hpp"
#include "transcribe/parakeet.h"

#include <optional>
#include <vector>

struct ggml_compute_params {
    int thread, threads;
};
extern "C" bool llamafile_sgemm(const ggml_compute_params *, int64_t, int64_t, int64_t, const void *, int64_t, const void *, int64_t, void *, int64_t, int, int, int);

namespace cex {

class RnntDecoder {
  public:
    // Reads the predictor and joint weights from the model file. Returns null if the model is not a
    // two-layer Q8_0 RNN-T Parakeet; the engine's own decoder then does the work.
    static std::unique_ptr<RnntDecoder> from_gguf(const std::string & path);

    // Same contract as `transcribe_parakeet_decode_hook_fn`. A non-zero result selects the engine's decoder.
    int decode(const transcribe_parakeet_decoder_weights_view & w, const float * enc_out, int n_frames, float * io_h,
               float * io_c, int * io_last_token, int frame_offset, transcribe_parakeet_emitted_token * out,
               int max_tokens, int * n_out, const transcribe_parakeet_decode_capture * capture);

    // With a vocabulary, the engine uses its own decoder. It has the same weights as floats, and it reads 26 MB of them for
    // each token. While this object lives, the products of this thread use the Q8 weights and the thread team.
    class Assist {
      public:
        explicit Assist(RnntDecoder * d) { active_ = d; }
        ~Assist() {
            if (active_) active_->awake_.reset();
            active_ = nullptr;
        }
        Assist(const Assist &)             = delete;
        Assist & operator=(const Assist &) = delete;
    };
    // out = weights * x. False if the weights are not from this decoder.
    bool multiply(const float * weights, int rows, int cols, const float * x, float * out);

  private:
    friend bool ::llamafile_sgemm(const ggml_compute_params *, int64_t, int64_t, int64_t, const void *, int64_t, const void *, int64_t, void *, int64_t, int, int, int);
    static inline thread_local RnntDecoder * active_ = nullptr;
    static constexpr int kLayers = 2;

    RnntDecoder() = default;
    void predict(const transcribe_parakeet_decoder_weights_view & w, int token);
    const float * joint(const transcribe_parakeet_decoder_weights_view & w, const float * enc);

    int                      hidden_ = 0, joint_ = 0, vocab_ = 0;
    MappedFile               file_;
    const uint8_t *          embed_ = nullptr;  // Q8_0 rows in this file.
    Q8Matrix                 wx_[kLayers], wh_[kLayers], pred_, out_;
    std::vector<float>       h_, c_, next_h_, next_c_, gates_, pred_proj_, enc_proj_, hid_, logits_;
    std::vector<int8_t>      qx_, qh_;
    std::unique_ptr<float[], decltype(&std::free)> embed_cache_{ nullptr, &std::free };  // Wx[0] * embedding, by token
    std::vector<bool>        embed_cached_;
    std::vector<std::pair<const float *, const Q8Matrix *>> unpacked_;  // The weights of the engine, and the same matrix here.
    std::vector<float>        product_;
    std::unique_ptr<SpinTeam> team_;
    std::optional<SpinTeam::Session> awake_;
};

}  // namespace cex
