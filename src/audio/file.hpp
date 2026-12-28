// Audio files.
#pragma once
#include "../base/files.hpp"

#include <span>

struct OpaqueExtAudioFile;

namespace cex {

inline constexpr int kSampleRate = 16'000;
constexpr int64_t samples_to_ms(size_t n) { return static_cast<int64_t>(n) * 1000 / kSampleRate; }
constexpr size_t  ms_to_samples(int64_t ms) { return static_cast<size_t>(ms) * kSampleRate / 1000; }

// Reads a sound or video file of any format that macOS knows, as 16 kHz mono: the mean of all channels. A recording of four hours
// needs the memory of one piece, not 900 MB.
//
//     auto file = AudioReader::open(path);
//     do transcribe(*file->next(window));
//     while (!file->at_end());
class AudioReader {
  public:
    static Result<AudioReader> open(const std::string & path);
    Result<std::vector<float>> read(size_t samples);  // At most `samples` samples. Empty at the end of the file.
    Result<std::vector<float>> next(size_t window);   // The same, but it ends at a quiet place, so no word is in two pieces.
    [[nodiscard]] bool         at_end() const { return end_ && rest_.empty(); }
    [[nodiscard]] size_t       size() const { return size_; }  // The samples in the whole file, or 0 if the file does not tell it.
    [[nodiscard]] int          rate() const { return rate_; }  // Of the file, like `channels`.
    [[nodiscard]] int          channels() const { return channels_; }

  private:
    struct Close {
        void operator()(OpaqueExtAudioFile * file) const;
    };
    AudioReader() = default;
    Result<>           fill(size_t samples);
    std::vector<float> take(size_t samples);

    std::unique_ptr<OpaqueExtAudioFile, Close> file_;
    std::vector<float>                         rest_;  // The samples after the last piece.
    size_t                                     size_ = 0;
    int                                        rate_ = 0, channels_ = 0;
    bool                                       end_ = false;
};

// Reads a whole file. A 16-bit WAV file of 16 kHz mono, the format of our recordings, takes only 0.3 ms for each minute.
Result<std::vector<float>> read_audio(const std::string & path);

// Writes a 16-bit mono WAV file. The header is correct after each `add`, so a crash does not lose a recording.
class WavWriter {
  public:
    static Result<WavWriter> create(const std::string & path, int rate = kSampleRate);
    Result<>               add(std::span<const float> samples);
    [[nodiscard]] uint64_t bytes() const { return bytes_ + 44; }  // The size of the file.

  private:
    WavWriter(Fd file, int rate) : file_(std::move(file)), rate_(rate) {}
    Result<>             write_header();
    Fd                   file_;
    int                  rate_;
    uint64_t             bytes_ = 0;  // Of the samples.
    std::vector<int16_t> buffer_;
};
Result<> write_wav(const std::string & path, std::span<const float> samples);

}  // namespace cex
