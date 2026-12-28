// Greedy RNN-T decoder for Parakeet on Q8_0 weights.
#pragma once
#include "q8.hpp"
#include "spin_team.hpp"
#include "transcribe/parakeet.h"

#include <memory>
#include <string>
#include <vector>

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

  private:
    static constexpr int kLayers = 2;

    RnntDecoder() = default;
    void predict(const transcribe_parakeet_decoder_weights_view & w, int token);
    const float * joint(const transcribe_parakeet_decoder_weights_view & w, const float * enc);

    int                      hidden_ = 0, joint_ = 0, vocab_ = 0;
    const uint8_t *          embed_ = nullptr;  // Q8_0 rows in the mapped file
    std::shared_ptr<void>    file_;             // keeps the mapping alive
    Q8Matrix                 wx_[kLayers], wh_[kLayers], pred_, out_;
    std::vector<float>       h_, c_, next_h_, next_c_, gates_, pred_proj_, enc_proj_, hid_, logits_;
    std::vector<int8_t>      qx_, qh_;
    std::unique_ptr<float[], decltype(&std::free)> embed_cache_{ nullptr, &std::free };  // Wx[0] * embedding, by token
    std::vector<bool>        embed_cached_;
    std::unique_ptr<SpinTeam> team_;
};

}  // namespace cex
