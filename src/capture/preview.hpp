// The small picture of a capture, for a card on the screen or a row in the list.
//
//     const CapturePreview p = co_await load_capture_preview(capture.path, capture.kind, 480);
#pragma once
#include "../base/async.hpp"
#include "../ui/canvas.hpp"
#include "store.hpp"

namespace cex {

struct CapturePreview {
    ui::Image picture;                     // The first frame of a recording. Empty if the file has no picture.
    int64_t   bytes = 0, duration_ms = 0;  // The duration and the sound of a recording.
    bool      audio = false;
};
// Reads the file on a worker thread, and continues on the main thread. `max_pixels` limits the longer side.
Task<CapturePreview> load_capture_preview(std::string path, CaptureKind kind, int max_pixels);

}  // namespace cex
