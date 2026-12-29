// The sound file of a meeting track: a mono 16-bit WAV file of 16 kHz that grows. The samples go to the file before the header,
// so every player opens the file also after a crash. A long silence is a hole in the file and needs no space.
#pragma once
#include "../audio/file.hpp"

namespace cex {

class TrackWriter {
  public:
    static Result<TrackWriter> create(const std::string & path);
    static Result<TrackWriter> open(const std::string & path);  // After a crash. The size of the file counts, not its header.

    Result<>                                 add(std::span<const float> pcm);
    Result<>                                 skip(int64_t samples);
    [[nodiscard]] int64_t                    samples() const { return samples_; }
    [[nodiscard]] Result<std::vector<float>> read(int64_t begin, int64_t end) const;

  private:
    explicit TrackWriter(Fd file) : file_(std::move(file)) {}
    Result<> grow(int64_t samples);

    Fd      file_;
    int64_t samples_ = 0;
};

}  // namespace cex
