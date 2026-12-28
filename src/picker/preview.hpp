// Small pictures of files, loaded in the background.
#pragma once
#include "../base/async.hpp"
#include "../ui/canvas.hpp"

namespace cex {

struct Preview {
    ui::Image image;    // Null if the file is not a picture, or if it is too large.
    ui::Size  pixels;   // Of the file.
    bool      loading = false;
};
// A picture, or the first frame of a video. `side` limits the longer side of the image. Continues on the main thread.
Task<Preview> load_preview(std::string path, int side);

}  // namespace cex
