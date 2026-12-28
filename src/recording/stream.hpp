// Where a recording comes from: the frames and the sound of ScreenCaptureKit, and the clicks and the keys of the user.
// A test replaces this with its own source.
#pragma once
#include "../base/async.hpp"
#include "../base/signal.hpp"
#include "layers.hpp"
#include "movie_writer.hpp"

namespace cex {

// One window, or an area of a display, or a full display if the area is empty.
struct RecordingTarget {
    uint32_t display = 0, window = 0;  // Display 0: the main display, or the display with the largest part of the area.
    ui::Rect area;                     // In screen points, see `ui::Screen`.
};

struct RecordingOptions {
    int         frame_rate   = 60;                  // 24, 30, or 60.
    int         max_height   = 0;                   // Pixels. 0: no limit.
    VideoCodec  codec        = VideoCodec::h264;
    double      quality      = 1;                   // A factor for the bit rate.
    bool        scale_1x     = false;               // One pixel for each point, also on a Retina screen.
    bool        system_audio = false, microphone = true;
    std::string microphone_uid;                     // Empty: the default microphone.
    bool        clicks = false, shortcuts = false;  // Saves these layers next to the movie. See `layers.hpp`.
};

// A recording of a display hides Cex. Windows with these titles are a part of the movie, if `sharingType` allows it.
inline constexpr std::string_view kCameraWindow = "CexCameraPiP", kDrawingWindow = "CexAnnotCanvas";

namespace rec {

class Stream {
  public:
    struct Source {
        ui::Rect area;        // The recorded part of the screens, in screen points.
        Pixels   size;        // At full resolution.
        bool     microphone;  // The user allows it.
    };
    virtual ~Stream() = default;
    virtual Task<Result<Source>> find(const RecordingTarget & target, const RecordingOptions & options) = 0;
    // `sample` runs on a thread of the stream. `stopped` runs if the stream ends on its own.
    virtual Task<Result<>> start(const RecordingOptions & options, Pixels size, Fn<void(Track, CMSampleBufferRef)> sample, Fn<void(Error)> stopped) = 0;
    virtual void           show_windows() = 0;  // The camera or the tools for drawing opened, and they belong into the movie.
    virtual void           stop() = 0;          // Waits for the last sample, so it runs on a worker thread.
};
std::unique_ptr<Stream> screen_stream();

// Reports clicks and shortcuts in other apps, until the result is destroyed. The points are screen points.
Subscription watch_input(bool clicks, bool shortcuts, Fn<void(LayerEvent)> f);

}  // namespace rec
}  // namespace cex
