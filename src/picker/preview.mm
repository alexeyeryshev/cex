#include "preview.hpp"

#include "../base/apple.h"
#include "../base/files.hpp"

#import <AVFoundation/AVFoundation.h>
#import <ImageIO/ImageIO.h>

namespace cex {
namespace {

constexpr int64_t kMaxBytes  = 32 << 20;
constexpr float   kMaxPixels = 32e6f;  // The decoder needs 4 bytes for each pixel.

Preview load_picture(const std::string & path, int side) {
    const Cf<CGImageSourceRef> source(CGImageSourceCreateWithURL((__bridge CFURLRef)ns_url(path), nullptr));
    if (!source) return {};
    NSDictionary * const facts = CFBridgingRelease(CGImageSourceCopyPropertiesAtIndex(source.get(), 0, nullptr));
    Preview              out{ .pixels = { [facts[(__bridge NSString *)kCGImagePropertyPixelWidth] floatValue], [facts[(__bridge NSString *)kCGImagePropertyPixelHeight] floatValue] } };
    if (out.pixels.w * out.pixels.h > kMaxPixels) return {};
    NSDictionary * const options = @{
        (__bridge NSString *)kCGImageSourceCreateThumbnailFromImageAlways : @YES,
        (__bridge NSString *)kCGImageSourceCreateThumbnailWithTransform : @YES,
        (__bridge NSString *)kCGImageSourceShouldCacheImmediately : @YES,
        (__bridge NSString *)kCGImageSourceThumbnailMaxPixelSize : @(side),
    };
    if (const Cf<CGImageRef> image{ CGImageSourceCreateThumbnailAtIndex(source.get(), 0, (__bridge CFDictionaryRef)options) }) out.image = ui::Image(image.get());
    return out;
}

Task<Preview> load_frame(std::string path, int side) {
    AVURLAsset * const    video = [AVURLAsset URLAssetWithURL:ns_url(path) options:nil];
    const Later<ui::Size> pixels;
    [video loadTracksWithMediaType:AVMediaTypeVideo
                 completionHandler:^(NSArray<AVAssetTrack *> * tracks, NSError *) {
        AVAssetTrack * const track = tracks.firstObject;
        const CGRect         r     = track ? CGRectApplyAffineTransform({ CGPointZero, track.naturalSize }, track.preferredTransform) : CGRectZero;
        pixels.send({ static_cast<float>(r.size.width), static_cast<float>(r.size.height) });
    }];
    Preview out{ .pixels = co_await pixels };
    if (out.pixels.w <= 0) co_return out;
    AVAssetImageGenerator * const maker = [[AVAssetImageGenerator alloc] initWithAsset:video];
    maker.appliesPreferredTrackTransform = YES;
    maker.maximumSize                    = CGSizeMake(side, side);
    const Later<ui::Image> frame;
    [maker generateCGImageAsynchronouslyForTime:CMTimeMake(1, 30)
                              completionHandler:^(CGImageRef image, CMTime, NSError *) {
        frame.send(image ? ui::Image(image) : ui::Image());
        (void)maker;  // It must live until here.
    }];
    out.image = co_await frame;
    co_return out;
}

}  // namespace

Task<Preview> load_preview(std::string path, int side) {
    const auto type = extension(path);
    const auto file = file_info(path);
    if (!file || file->folder || file->link || file->size == 0) co_return Preview{};
    if (type == "mp4" || type == "mov") co_return co_await load_frame(std::move(path), side);
    if (file->size > kMaxBytes) co_return Preview{};
    co_await background();
    Preview out = load_picture(path, side);
    co_await main_thread();
    co_return out;
}

}  // namespace cex
