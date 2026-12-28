// Writes the frames and the sound of a recording into an MP4 file while they arrive. This is the part behind `SCStream`:
// sample buffers in, file out. A test sends its own buffers.
//
//   auto movie = MovieWriter::create("/Users/me/Movies/demo.mp4", { .size = { 1920, 1080 } });
//   (*movie)->add(Track::video, sample);
//   auto saved = (*movie)->finish();
//
// The file grows in a hidden folder next to its place, and `finish` moves it there. So a crash leaves no damaged movie
// under this name. Each function can run on any thread.
#pragma once
#include "movie_format.hpp"

typedef struct opaqueCMSampleBuffer * CMSampleBufferRef;
#ifdef __OBJC__
@class NSDictionary;
#endif

namespace cex::rec {

enum class Track : uint8_t { video, system, microphone };

Nanos host_now();  // The clock of the samples.

class MovieWriter : NoCopy {
  public:
    struct Options {
        Pixels     size;
        int        frame_rate   = 60;
        VideoCodec codec        = VideoCodec::h264;
        double     quality      = 1;
        bool       system_audio = false, microphone = false;
    };
    static Result<std::unique_ptr<MovieWriter>> create(const std::string & path, const Options & options);
    ~MovieWriter();  // Deletes a movie without an end.

    // True if the movie took the sample. It takes no samples from a pause, and no sound before the first frame. An error
    // means that the movie cannot continue.
    Result<bool> add(Track track, CMSampleBufferRef sample);
    void         pause(Nanos at);  // During a pause, nothing happens here.
    void         resume(Nanos at);
    void         mute(Track track, bool on);
    // The loudness of the last sound, from 0 to 1.
    [[nodiscard]] float level(Track track) const;
    [[nodiscard]] std::optional<Nanos> first_frame() const;  // Its time stamp.
    [[nodiscard]] Nanos                time(Nanos at) const;  // In the movie. Zero before the first frame.
    // Waits until the file is complete. The last frame stays until now, or until the start of a pause.
    Result<> finish(std::chrono::seconds limit = std::chrono::seconds(20));

  private:
    struct Impl;
    explicit MovieWriter(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

#ifdef __OBJC__
// The settings of the encoders. The export uses them too.
NSDictionary * video_settings(const MovieWriter::Options & o);
NSDictionary * audio_settings();
#endif

}  // namespace cex::rec
