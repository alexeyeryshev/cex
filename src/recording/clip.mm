#include "clip.hpp"

#include "../base/apple.h"
#include "../base/files.hpp"

#import <AVFoundation/AVFoundation.h>
#import <AppKit/AppKit.h>
#include <copyfile.h>
#include <sys/stat.h>

// The video, and what the editor draws over it. The pointer belongs to the view of the window.
@interface CexVideo : NSView {
  @public
    std::function<void(NSRect)> draw;
}
@end
@implementation CexVideo
- (BOOL)isFlipped {
    return YES;
}
- (NSView *)hitTest:(NSPoint)point {
    return nil;
}
- (void)drawRect:(NSRect)dirty {
    if (draw) draw(dirty);
}
@end

namespace cex::rec {
namespace {

using Sample = Cf<CMSampleBufferRef>;
using Pixels32 = Cf<CVPixelBufferRef>;

constexpr int64_t kMaxBytes = 4ll << 30;
constexpr size_t  kParts    = 300;
constexpr double  kSame     = 0.005;  // Seconds. A smaller cut is no change.

CMTime cm_time(double seconds) { return CMTimeMakeWithSeconds(seconds, 90'000); }

NSDictionary * float_sound() { return @{ AVFormatIDKey : @(kAudioFormatLinearPCM), AVLinearPCMIsFloatKey : @YES, AVLinearPCMBitDepthKey : @32, AVLinearPCMIsNonInterleaved : @NO }; }

Task<NSArray<AVAssetTrack *> *> tracks_of(AVAsset * asset, AVMediaType type) {
    const Later<NSArray<AVAssetTrack *> *> answer;
    [asset loadTracksWithMediaType:type completionHandler:^(NSArray<AVAssetTrack *> * tracks, NSError *) { answer.send(tracks ?: @[]); }];
    co_return co_await answer;
}
Task<std::string> name_of_track(AVAssetTrack * track) {
    const Later<bool> loaded;
    [track loadValuesAsynchronouslyForKeys:@[ @"commonMetadata" ] completionHandler:^{ loaded.send(true); }];
    co_await loaded;
    for (AVMetadataItem * item in track.commonMetadata)
        if ([item.commonKey isEqualToString:AVMetadataCommonKeyTitle] && item.stringValue.length) co_return str(item.stringValue);
    co_return std::string();
}

}  // namespace

struct Clip::Media {
    AVURLAsset *              asset = nil;
    AVAssetTrack *            video = nil, * microphone = nil, * system = nil;
    NSArray<AVAssetTrack *> * sounds = @[];

    // The player and the export use this.
    [[nodiscard]] AVAudioMix * mix(const Edits & e) const {
        NSMutableArray<AVAudioMixInputParameters *> * const all = [NSMutableArray new];
        for (const auto & [track, volume] : { std::pair(microphone, e.microphone), std::pair(system, e.system) }) {
            if (!track) continue;
            AVMutableAudioMixInputParameters * const p = [AVMutableAudioMixInputParameters audioMixInputParametersWithTrack:track];
            [p setVolume:volume.gain() atTime:kCMTimeZero];
            [all addObject:p];
        }
        AVMutableAudioMix * const out = [AVMutableAudioMix audioMix];
        out.inputParameters           = all;
        return out;
    }
    [[nodiscard]] Result<> write(const ClipInfo & clip, const Edits & edits, const ExportOptions & options, const std::string & path, const std::function<void(double)> & progress,
                                 const std::stop_token & stop) const;
};

bool ClipInfo::same(const Edits & e) const {
    return e.start <= kSame && e.end >= seconds - kSame && (!microphone || e.microphone.gain() == 1) && (!system || e.system.gain() == 1) && layer_times(e.layers, 1).empty();
}
Pixels export_size(Pixels size, int long_edge) {
    const int now = std::max(size.w, size.h);
    if (long_edge <= 0 || long_edge >= now) return size;
    const auto side = [&](int v) { return std::max(16, static_cast<int>(std::lround(v * static_cast<double>(long_edge) / now / 2)) * 2); };
    return { side(size.w), side(size.h) };
}
int64_t export_bytes(const ClipInfo & clip, const Edits & edits, const ExportOptions & options) {
    const double now = std::max({ clip.size.w, clip.size.h, 1 }), scale = options.long_edge > 0 ? std::min(options.long_edge / now, 1.0) : 1;
    return clip.seconds > 0 ? std::llround(static_cast<double>(clip.bytes) * std::clamp((edits.end - edits.start) / clip.seconds, 0.0, 1.0) * scale * scale * options.quality) : 0;
}
std::string estimate_label(int64_t bytes) {
    const auto b = static_cast<double>(bytes);
    if (bytes <= 0) return "…";
    if (b < 1e6) return std::format("~{:.0f} KB", std::ceil(b / 1e3));
    return b < 1e9 ? std::format("~{:.2f} MB", b / 1e6) : std::format("~{:.1f} GB", b / 1e9);
}
std::pair<int, int> sound_tracks(std::span<const std::string> names) {
    int        microphone = -1, system = -1;
    const auto has = [](std::string_view name, std::initializer_list<std::string_view> words) { return std::ranges::any_of(words, [&](auto w) { return name.contains(w); }); };
    for (int i = 0; const std::string & name : names) {
        const std::string low = lower(name);
        if (microphone < 0 && has(low, { "mic", "voice" })) microphone = i;
        else if (system < 0 && has(low, { "sys", "desktop", "app" })) system = i;
        ++i;
    }
    // A movie of another app has other names.
    const int n = static_cast<int>(names.size());
    if (microphone < 0 && system != 0 && n > 0) microphone = 0;
    if (microphone < 0 && n > 1) microphone = 1;
    if (system < 0 && n > 1) system = microphone == 0 ? 1 : 0;
    return { microphone, system };
}

Task<Result<std::shared_ptr<Clip>>> Clip::open(std::string path) {
    const auto file = file_info(path);
    if (!file || file->folder || file->link || file->size <= 0 || file->size > kMaxBytes) co_return fail("Not a movie: {}", path);
    auto        clip  = std::make_shared<Clip>();
    auto        media = std::make_shared<Media>();
    ClipInfo &  info  = clip->info;
    info              = { .path = path, .bytes = file->size, .layers = load_layers(path) };
    clip->media       = media;
    media->asset      = [AVURLAsset URLAssetWithURL:ns_url(path) options:@{ AVURLAssetPreferPreciseDurationAndTimingKey : @YES }];
    media->video      = (co_await tracks_of(media->asset, AVMediaTypeVideo)).firstObject;
    media->sounds     = co_await tracks_of(media->asset, AVMediaTypeAudio);
    if (!media->video) co_return fail("This file has no video");

    std::vector<std::string> names;
    for (NSUInteger i = 0; i < media->sounds.count; ++i) names.push_back(co_await name_of_track(media->sounds[i]));
    const auto [microphone, system] = sound_tracks(names);
    media->microphone = microphone < 0 ? nil : media->sounds[static_cast<NSUInteger>(microphone)];
    media->system     = system < 0 ? nil : media->sounds[static_cast<NSUInteger>(system)];
    const CGSize size = CGSizeApplyAffineTransform(media->video.naturalSize, media->video.preferredTransform);
    const double seconds = CMTimeGetSeconds(media->asset.duration), rate = media->video.nominalFrameRate;
    info.size       = { static_cast<int>(std::lround(std::abs(size.width))), static_cast<int>(std::lround(std::abs(size.height))) };
    info.seconds    = std::isfinite(seconds) ? seconds : 0;
    info.frame_rate = std::isfinite(rate) && rate > 1 ? rate : 60;
    info.microphone = media->microphone != nil;
    info.system     = media->system != nil;
    if (info.seconds <= 0 || info.size.w <= 0 || info.size.h <= 0) co_return fail("This movie is empty");
    co_return clip;
}

Task<std::vector<FilmPicture>> Clip::film(std::vector<double> times, double tolerance) const {
    if (times.empty()) co_return std::vector<FilmPicture>();
    AVAssetImageGenerator * const make    = [AVAssetImageGenerator assetImageGeneratorWithAsset:media->asset];
    make.appliesPreferredTrackTransform   = YES;
    make.maximumSize                      = CGSizeMake(320, 180);
    make.requestedTimeToleranceBefore     = cm_time(tolerance);
    make.requestedTimeToleranceAfter      = cm_time(tolerance);
    NSMutableArray<NSValue *> * const all = [NSMutableArray new];
    for (const double t : times) [all addObject:[NSValue valueWithCMTime:cm_time(t)]];
    const auto                            film = std::make_shared<std::vector<FilmPicture>>();
    const auto                            left = std::make_shared<size_t>(times.size());
    const Later<std::vector<FilmPicture>> done;
    [make generateCGImagesAsynchronouslyForTimes:all completionHandler:^(CMTime at, CGImageRef image, CMTime, AVAssetImageGeneratorResult, NSError *) {
        on_main([=, picture = ui::Image(image)] {
            if (picture) film->push_back({ CMTimeGetSeconds(at), picture });
            if (--*left == 0) std::ranges::sort(*film, {}, &FilmPicture::time), done.set(std::move(*film));
        });
    }];
    co_return co_await done;
}

Task<std::vector<float>> Clip::loudness(Track track) const {
    const auto           all     = media;
    const double         seconds = info.seconds;
    AVAssetTrack * const sound   = track == Track::microphone ? all->microphone : all->system;
    std::vector<float>   out(kParts);
    if (!sound) co_return out;
    co_await background(Qos::utility);
    AVAssetReader * const            reader = [AVAssetReader assetReaderWithAsset:all->asset error:nil];
    AVAssetReaderTrackOutput * const output = [AVAssetReaderTrackOutput assetReaderTrackOutputWithTrack:sound outputSettings:float_sound()];
    output.alwaysCopiesSampleData           = NO;
    [reader addOutput:output];
    [reader startReading];
    while (const Sample s{ [output copyNextSampleBuffer] }) {
        const auto * const format = CMAudioFormatDescriptionGetStreamBasicDescription(CMSampleBufferGetFormatDescription(s.get()));
        size_t             size   = 0;
        char *             bytes  = nullptr;
        if (!format || format->mChannelsPerFrame == 0 || CMBlockBufferGetDataPointer(CMSampleBufferGetDataBuffer(s.get()), 0, nullptr, &size, &bytes) != noErr) continue;
        const std::span values(reinterpret_cast<const float *>(bytes), size / sizeof(float));
        const double    first = CMTimeGetSeconds(CMSampleBufferGetPresentationTimeStamp(s.get())) / seconds * kParts, step = kParts / (seconds * format->mSampleRate * format->mChannelsPerFrame);
        for (size_t i = 0; i < values.size(); ++i)
            if (const double at = first + static_cast<double>(i) * step; at >= 0 && at < kParts) out[static_cast<size_t>(at)] = std::max(out[static_cast<size_t>(at)], std::abs(values[i]));
    }
    if (const float loudest = std::ranges::max(out); loudest > 0.001f)
        for (float & v : out) v /= loudest;
    co_await main_thread();
    co_return out;
}

// --- The export -------------------------------------------------------------------------------------------------

namespace {

// The pictures of the movie. A click or a shortcut that moves over a still picture adds more of them.
struct Pictures {
    AVAssetReaderTrackOutput * source;
    double                     time, end, step;
    std::vector<double>        extra;  // When the layers change.
    Sample                     now{}, following{ [source copyNextSampleBuffer] };
    double                     until = 0;
    size_t                     used  = 0;

    static double time_of(const Sample & s) { return CMTimeGetSeconds(CMSampleBufferGetPresentationTimeStamp(s.get())); }
    bool          next() {
        while (used < extra.size() && extra[used] < time + 0.75 * step) ++used;
        if (now && used < extra.size() && extra[used] < until - 0.25 * step) return time = extra[used], true;
        now = std::move(following);
        if (!now) return false;
        time      = std::max(time, time_of(now));  // The first picture can be older than the cut.
        following = Sample([source copyNextSampleBuffer]);
        until     = following ? time_of(following) : end;
        return true;
    }
};

Pixels32 with_layers(CVPixelBufferRef picture, CVPixelBufferPoolRef pool, const Layers & layers, double time) {
    CVPixelBufferRef copy = nullptr;
    if (CVPixelBufferPoolCreatePixelBuffer(nullptr, pool, &copy) != kCVReturnSuccess) return {};
    Pixels32 out(copy);
    CVPixelBufferLockBaseAddress(picture, kCVPixelBufferLock_ReadOnly);
    CVPixelBufferLockBaseAddress(copy, 0);
    const size_t w = CVPixelBufferGetWidth(copy), h = CVPixelBufferGetHeight(copy), from = CVPixelBufferGetBytesPerRow(picture), to = CVPixelBufferGetBytesPerRow(copy);
    auto * const pixels = static_cast<char *>(CVPixelBufferGetBaseAddress(copy));
    for (size_t y = 0; y < h; ++y) std::memcpy(pixels + y * to, static_cast<const char *>(CVPixelBufferGetBaseAddress(picture)) + y * from, w * 4);
    {
        const Cf<CGColorSpaceRef> srgb(CGColorSpaceCreateWithName(kCGColorSpaceSRGB));
        const Cf<CGContextRef>    context(CGBitmapContextCreate(pixels, w, h, 8, to, srgb.get(), static_cast<uint32_t>(kCGImageAlphaNoneSkipFirst) | static_cast<uint32_t>(kCGBitmapByteOrder32Little)));
        CGContextTranslateCTM(context.get(), 0, static_cast<CGFloat>(h));
        CGContextScaleCTM(context.get(), 1, -1);
        const ui::Rect all{ 0, 0, static_cast<float>(w), static_cast<float>(h) };
        ui::Canvas     canvas(context.get(), all, 1);
        draw_layers(canvas, all, layers, time);
    }
    CVPixelBufferUnlockBaseAddress(copy, 0);
    CVPixelBufferUnlockBaseAddress(picture, kCVPixelBufferLock_ReadOnly);
    CVBufferPropagateAttachments(picture, copy);
    return out;
}

}  // namespace

Result<> Clip::Media::write(const ClipInfo & clip, const Edits & edits, const ExportOptions & options, const std::string & path, const std::function<void(double)> & progress,
                            const std::stop_token & stop) const {
    NSError *             error  = nil;
    AVAssetReader * const reader = [AVAssetReader assetReaderWithAsset:asset error:&error];
    AVAssetWriter * const writer = [AVAssetWriter assetWriterWithURL:ns_url(path) fileType:AVFileTypeMPEG4 error:&error];
    if (!reader || !writer) return fail("Export failed: {}", str(error));
    reader.timeRange                   = CMTimeRangeFromTimeToTime(cm_time(edits.start), cm_time(edits.end));
    writer.shouldOptimizeForNetworkUse = YES;

    const int           rate   = clip.frame_rate > 31 ? 60 : 30;
    const CGSize        full   = video.naturalSize;
    const Pixels        size   = export_size({ static_cast<int>(full.width), static_cast<int>(full.height) }, options.long_edge);
    const VideoCodec    codec  = playable_size(size, VideoCodec::h264) == size ? VideoCodec::h264 : VideoCodec::hevc;
    std::vector<double> extra  = layer_times(edits.layers, 1.0 / rate);
    std::erase_if(extra, [&](double t) { return t < edits.start || t > edits.end; });
    const bool          draws  = !extra.empty();
    NSDictionary * const format = @{ (id)kCVPixelBufferPixelFormatTypeKey : @(draws ? kCVPixelFormatType_32BGRA : kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange) };
    AVAssetReaderTrackOutput * const pictures = [AVAssetReaderTrackOutput assetReaderTrackOutputWithTrack:video outputSettings:format];
    pictures.alwaysCopiesSampleData           = NO;
    [reader addOutput:pictures];
    AVAssetWriterInput * const screen = [AVAssetWriterInput assetWriterInputWithMediaType:AVMediaTypeVideo
                                                                           outputSettings:video_settings({ .size = size, .frame_rate = rate, .codec = codec, .quality = options.quality })];
    screen.transform                  = video.preferredTransform;
    NSMutableDictionary * const pool  = [format mutableCopy];
    pool[(id)kCVPixelBufferWidthKey] = @(full.width), pool[(id)kCVPixelBufferHeightKey] = @(full.height);
    AVAssetWriterInputPixelBufferAdaptor * const frames = [AVAssetWriterInputPixelBufferAdaptor assetWriterInputPixelBufferAdaptorWithAssetWriterInput:screen sourcePixelBufferAttributes:pool];
    [writer addInput:screen];

    // Many players play only the first sound track, so the export joins them.
    NSMutableArray<AVAssetTrack *> * const heard = [sounds mutableCopy];
    if (edits.microphone.gain() <= 0 && microphone) [heard removeObject:microphone];
    if (edits.system.gain() <= 0 && system) [heard removeObject:system];
    AVAssetReaderAudioMixOutput * sound = nil;
    AVAssetWriterInput *          voice = nil;
    if (heard.count) {
        sound          = [AVAssetReaderAudioMixOutput assetReaderAudioMixOutputWithAudioTracks:heard audioSettings:float_sound()];
        sound.audioMix = mix(edits);
        voice          = [AVAssetWriterInput assetWriterInputWithMediaType:AVMediaTypeAudio outputSettings:audio_settings()];
        [reader addOutput:sound];
        [writer addInput:voice];
    }
    if (![reader startReading] || ![writer startWriting]) return fail("Export failed: {}", str(reader.error ?: writer.error));
    [writer startSessionAtSourceTime:cm_time(edits.start)];

    const dispatch_group_t work = dispatch_group_create();
    const auto             feed = [&](AVAssetWriterInput * input, std::function<bool()> next) {  // A block copies a value, but not what a reference names.
        dispatch_group_enter(work);
        [input requestMediaDataWhenReadyOnQueue:dispatch_queue_create("cex.export", DISPATCH_QUEUE_SERIAL) usingBlock:^{
            while (input.readyForMoreMediaData) {
                if (!stop.stop_requested() && next()) continue;
                [input markAsFinished];
                return dispatch_group_leave(work);
            }
        }];
    };
    Pictures all{ .source = pictures, .time = edits.start, .end = edits.end, .step = 1.0 / rate, .extra = std::move(extra) };
    feed(screen, [&] {
        if (!all.next()) return false;
        progress((all.time - edits.start) / (edits.end - edits.start));
        const CVPixelBufferRef picture = CMSampleBufferGetImageBuffer(all.now.get());
        const Pixels32         drawn   = draws && layers_show(edits.layers, all.time) ? with_layers(picture, frames.pixelBufferPool, edits.layers, all.time) : Pixels32();
        return static_cast<bool>([frames appendPixelBuffer:drawn ? drawn.get() : picture withPresentationTime:cm_time(all.time)]);
    });
    if (sound) feed(voice, [&] {
        const Sample s([sound copyNextSampleBuffer]);
        return s && [voice appendSampleBuffer:s.get()];
    });
    dispatch_group_wait(work, DISPATCH_TIME_FOREVER);

    if (stop.stop_requested()) return [reader cancelReading], [writer cancelWriting], fail("Cancelled");
    if (reader.status == AVAssetReaderStatusFailed || writer.status == AVAssetWriterStatusFailed) return [writer cancelWriting], fail("Export failed: {}", str(reader.error ?: writer.error));
    [writer endSessionAtSourceTime:cm_time(edits.end)];
    const dispatch_semaphore_t done = dispatch_semaphore_create(0);
    [writer finishWritingWithCompletionHandler:^{ dispatch_semaphore_signal(done); }];
    dispatch_semaphore_wait(done, DISPATCH_TIME_FOREVER);
    if (writer.status != AVAssetWriterStatusCompleted) return fail("Export failed: {}", str(writer.error));
    return {};
}

namespace {

// The movie grows in a hidden folder next to its place, because macOS can leave files of its own there after an error.
Result<> save_movie(const std::string & to, const std::function<Result<>(const std::string &)> & make) {
    std::string folder = folder_of(to) + "/.cex-export-XXXXXX";
    if (!::mkdtemp(folder.data())) return os_error("create", folder);
    const std::string part  = folder + "/movie.mp4";
    auto              saved = make(part);
    if (saved && (::chmod(part.c_str(), 0644) != 0 || ::rename(part.c_str(), to.c_str()) != 0)) saved = os_error("save", to);
    (void) remove_tree(folder);
    return saved;
}

}  // namespace

Task<Result<>> Clip::save(Edits edits, ExportOptions options, std::string to, Fn<void(double)> progress, std::stop_token stop) const {
    const auto     all    = media;
    const ClipInfo clip   = info;
    const auto     report = std::make_shared<Fn<void(double)>>(std::move(progress));
    co_await background();
    const auto saved = save_movie(to, [&](const std::string & part) -> Result<> {
        if (clip.same(edits) && export_size(clip.size, options.long_edge) == clip.size && options.quality >= 1) {
            if (::copyfile(clip.path.c_str(), part.c_str(), nullptr, COPYFILE_CLONE) != 0) return os_error("copy", clip.path);
            return {};
        }
        return all->write(clip, edits, options, part, [&, last = -1](double done) mutable {
            if (const int percent = static_cast<int>(done * 100); std::exchange(last, percent) != percent) on_main([report, done] { (*report)(done); });
        }, stop);
    });
    if (saved) remove_file(layers_path(to));  // The picture contains the layers now, so an older file must not draw them again.
    co_await main_thread();
    co_return saved;
}

// --- The player -------------------------------------------------------------------------------------------------

namespace {

class MacPlayer final : public Player {
  public:
    explicit MacPlayer(std::shared_ptr<Clip::Media> media) : media_(std::move(media)) {
        AVPlayerItem * const item = [AVPlayerItem playerItemWithAsset:media_->asset];
        player_                   = [AVPlayer playerWithPlayerItem:item];
        player_.actionAtItemEnd   = AVPlayerActionAtItemEndPause;
        const auto alive          = alive_.weak();  // macOS can call a block one more time after the end of the player.
        clock_ = [player_ addPeriodicTimeObserverForInterval:CMTimeMake(1, 60) queue:dispatch_get_main_queue() usingBlock:^(CMTime t) {
            if (alive.expired()) return;
            if (const double now = CMTimeGetSeconds(t); !seeks_ && std::isfinite(now) && moved) moved(now);
        }];
        end_ = [NSNotificationCenter.defaultCenter addObserverForName:AVPlayerItemDidPlayToEndTimeNotification object:item queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *) {
            if (!alive.expired() && ended) ended();
        }];
    }
    ~MacPlayer() override {
        [player_ pause];
        [player_ removeTimeObserver:clock_];
        [NSNotificationCenter.defaultCenter removeObserver:end_];
        if (cover_) cover_->draw = nullptr;
        [picture_ removeFromSuperview];
    }

    void play(double speed) override { [player_ playImmediatelyAtRate:static_cast<float>(speed)]; }
    void pause() override { [player_ pause]; }
    void seek(double time, bool exact) override {
        next_ = { time, exact };
        if (!seeks_) seek_next();
    }
    void set_volumes(const Edits & edits) override { player_.currentItem.audioMix = media_->mix(edits); }

    void attach(ui::Window & window, Fn<void(ui::Canvas &)> over) override {
        over_    = std::move(over);
        layer_   = [AVPlayerLayer playerLayerWithPlayer:player_];
        picture_ = [CexVideo new];
        cover_   = [CexVideo new];
        picture_.wantsLayer = cover_.wantsLayer = YES;
        picture_.layer.backgroundColor = NSColor.blackColor.CGColor;
        picture_.layer.cornerCurve     = kCACornerCurveContinuous;
        picture_.layer.masksToBounds   = YES;
        cover_->draw = [this](NSRect dirty) {
            CGContextRef const context = NSGraphicsContext.currentContext.CGContext;
            CGContextTranslateCTM(context, -frame_.x, -frame_.y);
            const ui::Rect area{ static_cast<float>(dirty.origin.x), static_cast<float>(dirty.origin.y), static_cast<float>(dirty.size.width), static_cast<float>(dirty.size.height) };
            ui::Canvas     canvas(context, area.moved(frame_.x, frame_.y), static_cast<float>(cover_.window.backingScaleFactor), true);
            over_(canvas);
        };
        [picture_.layer addSublayer:layer_];
        [picture_ addSubview:cover_];
        [window.content() addSubview:picture_];
    }
    void place(ui::Rect r, float radius, bool draw_over) override {
        NSView * const window = picture_.superview;
        // The window puts its glass behind all other views, but the picture belongs behind the glass.
        if (window.subviews.firstObject != picture_) [window addSubview:picture_ positioned:NSWindowBelow relativeTo:nil];
        if (std::exchange(frame_, r) != r) {
            [CATransaction begin];
            CATransaction.disableActions = YES;
            picture_.frame               = NSMakeRect(r.x, r.y, r.w, r.h);
            picture_.layer.cornerRadius  = radius;
            cover_.frame = layer_.frame = picture_.bounds;
            [CATransaction commit];
            draw_over = true;
        }
        if (draw_over) cover_.needsDisplay = YES;
    }

  private:
    void seek_next() {
        const auto   to    = *std::exchange(next_, std::nullopt);
        const CMTime away  = to.exact ? kCMTimeZero : cm_time(0.03);
        const auto   alive = alive_.weak();  // The block runs on another thread, also after the end of this object.
        seeks_             = true;
        [player_ seekToTime:cm_time(to.time) toleranceBefore:away toleranceAfter:away completionHandler:^(BOOL) {
            on_main([this, alive] {
                if (alive.expired()) return;
                seeks_ = false;
                if (next_) seek_next();
            });
        }];
    }

    struct Target {
        double time;
        bool   exact;
    };
    std::shared_ptr<Clip::Media> media_;
    AVPlayer *                   player_ = nil;
    id                           clock_ = nil, end_ = nil;
    CexVideo *                   picture_ = nil, * cover_ = nil;
    AVPlayerLayer *              layer_ = nil;
    ui::Rect                     frame_;
    Fn<void(ui::Canvas &)>       over_;
    std::optional<Target>        next_;
    bool                         seeks_ = false;
    Alive                        alive_;
};

}  // namespace

std::unique_ptr<Player> make_player(const Clip & clip) { return std::make_unique<MacPlayer>(clip.media); }

void open_in_quicktime(const std::string & path) {
    NSURL * const app = [NSWorkspace.sharedWorkspace URLForApplicationWithBundleIdentifier:@"com.apple.QuickTimePlayerX"];
    if (app) [NSWorkspace.sharedWorkspace openURLs:@[ ns_url(path) ] withApplicationAtURL:app configuration:[NSWorkspaceOpenConfiguration configuration] completionHandler:nil];
    else [NSWorkspace.sharedWorkspace openURL:ns_url(path)];
}

}  // namespace cex::rec
