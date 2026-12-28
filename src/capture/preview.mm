#include "preview.hpp"

#include "../base/apple.h"
#include "../base/files.hpp"

#import <AVFoundation/AVFoundation.h>

namespace cex {

Task<CapturePreview> load_capture_preview(std::string path, CaptureKind kind, int max_pixels) {
    co_await background(Qos::utility);
    CapturePreview p;
    const auto     file = file_info(path);
    const bool     good = file && !file->folder && !file->link;
    if (good) p.bytes = file->size;
    if (good && kind != CaptureKind::recording) p.picture = ui::Image::load(path, max_pixels);
    co_await main_thread();
    if (!good || kind != CaptureKind::recording) co_return p;

    AVURLAsset * const            movie   = [AVURLAsset assetWithURL:ns_url(path)];
    AVAssetImageGenerator * const pictures = [AVAssetImageGenerator assetImageGeneratorWithAsset:movie];
    pictures.appliesPreferredTrackTransform = YES;
    pictures.maximumSize                    = CGSizeMake(max_pixels, max_pixels);
    const Later<double>    seconds;
    const Later<bool>      audio;
    const Later<ui::Image> picture;
    [movie loadTracksWithMediaType:AVMediaTypeVideo completionHandler:^(NSArray<AVAssetTrack *> * tracks, NSError *) {
        seconds.send(CMTimeGetSeconds(tracks.count ? tracks.firstObject.timeRange.duration : movie.duration));
    }];
    [movie loadTracksWithMediaType:AVMediaTypeAudio completionHandler:^(NSArray<AVAssetTrack *> * tracks, NSError *) { audio.send(tracks.count > 0); }];
    [pictures generateCGImageAsynchronouslyForTime:kCMTimeZero completionHandler:^(CGImageRef image, CMTime, NSError *) { picture.send(ui::Image(image)); }];
    const double s = co_await seconds;
    p.duration_ms  = s > 0 && s < 1e6 ? std::llround(s * 1000) : 0;  // A broken movie has no number.
    p.audio        = co_await audio;
    p.picture      = co_await picture;
    co_return p;
}

}  // namespace cex
