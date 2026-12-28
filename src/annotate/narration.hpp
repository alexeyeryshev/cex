// The voice of the user during a capture, on the same clock as the video and the pen.
//
//     narration.add(block.pcm, capture_ms);                         // Each block of the microphone.
//     narration.write(dir + "/audio.wav");
//     a.transcript = co_await transcribe(speech, narration.audio(), narration.start_ms(), options, stop);
#pragma once
#include "../asr/speech.hpp"
#include "../audio/file.hpp"
#include "package.hpp"

namespace cex::annotate {

class Narration {
  public:
    static constexpr size_t kMaxSamples = 10 * 60 * kSampleRate;

    void add(std::span<const float> pcm, int64_t now_ms);  // `now_ms` is the capture time at the end of the block.
    Result<> write(const std::string & path) const;        // Starts with silence, so its times are capture times.

    [[nodiscard]] const std::vector<float> & audio() const { return pcm_; }
    [[nodiscard]] int64_t                    start_ms() const { return start_ms_; }
    [[nodiscard]] int64_t                    end_ms() const { return start_ms_ + samples_to_ms(pcm_.size()); }
    // 0 if the sound goes on to the end of the capture. If not, the time of the last sound, and the user must know this.
    [[nodiscard]] int64_t stopped_at(int64_t duration_ms) const;

  private:
    std::vector<float> pcm_;
    int64_t            start_ms_ = 0;
};

// Adds the text of a piece of audio that starts at `t0`.
void add_piece(Transcript & t, const cex::Transcript & heard, int64_t t0, int64_t duration_ms);

// One piece after the other, so a dictation can run between two of them. A piece that fails is left out.
Task<std::optional<Transcript>> transcribe(Speech & speech, Pcm audio, int64_t start_ms, SpeechOptions options, std::stop_token stop);

}  // namespace cex::annotate
