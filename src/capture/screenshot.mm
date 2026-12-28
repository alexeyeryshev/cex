#include "screenshot.hpp"

#include "../base/apple.h"
#include "../base/files.hpp"
#include "bitmap.hpp"

#import <AppKit/AppKit.h>
#import <ImageIO/ImageIO.h>
#import <ScreenCaptureKit/ScreenCaptureKit.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#import <Vision/Vision.h>
#include <algorithm>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace cex {
namespace {

using ui::Rect, ui::Size;

Rect   from_cg(CGRect r) { return { static_cast<float>(r.origin.x), static_cast<float>(r.origin.y), static_cast<float>(r.size.width), static_cast<float>(r.size.height) }; }
CGRect to_cg(Rect r) { return CGRectMake(r.x, r.y, r.w, r.h); }
float  area(Rect r) { return r.w * r.h; }

Task<SCShareableContent *> shareable_content(std::chrono::nanoseconds deadline) {
    const Later<SCShareableContent *> answer;
    [SCShareableContent getShareableContentExcludingDesktopWindows:NO onScreenWindowsOnly:YES completionHandler:^(SCShareableContent * c, NSError *) { answer.send(c); }];
    after(deadline, [answer] { answer.set(nil); });
    co_return co_await answer;
}
// Starts one picture. The answer is empty if macOS gives no picture before the deadline.
Later<ui::Image> render(SCContentFilter * filter, Size pixels, Rect source, std::chrono::nanoseconds deadline) {
    const auto             side = [](float v) { return static_cast<size_t>(std::clamp(std::round(v), 1.f, 32768.f)); };
    const Later<ui::Image> answer;
    after(deadline, [answer] { answer.set({}); });
    const auto older = ^{
        SCStreamConfiguration * const config = [SCStreamConfiguration new];
        config.width                     = side(pixels.w);
        config.height                    = side(pixels.h);
        config.scalesToFit               = YES;
        config.showsCursor               = NO;
        config.ignoreShadowsSingleWindow = YES;  // The picture of a window has the size of the window.
        if (!source.empty()) config.sourceRect = to_cg(source);
        [SCScreenshotManager captureImageWithFilter:filter configuration:config completionHandler:^(CGImageRef i, NSError *) { answer.send(ui::Image(i)); }];
    };
    if (@available(macOS 26.0, *)) {
        if (filter.style != SCShareableContentStyleWindow) {
            // On these systems, only this function draws the shadows of the windows on a screen.
            SCScreenshotConfiguration * const config = [SCScreenshotConfiguration new];
            config.width          = static_cast<NSInteger>(side(pixels.w));
            config.height         = static_cast<NSInteger>(side(pixels.h));
            config.showsCursor    = NO;
            config.ignoreShadows  = NO;
            config.ignoreClipping = NO;
            config.dynamicRange   = SCScreenshotDynamicRangeSDR;
            if (!source.empty()) config.sourceRect = to_cg(source);
            [SCScreenshotManager captureScreenshotWithFilter:filter configuration:config completionHandler:^(SCScreenshotOutput * out, NSError *) {
                if (out.sdrImage) answer.send(ui::Image(out.sdrImage));
                else older();
            }];
            return answer;
        }
    }
    older();
    return answer;
}

SCContentFilter * without_this_app(SCDisplay * display, SCShareableContent * content) {
    NSMutableArray * const own = [NSMutableArray new];
    for (SCRunningApplication * app in content.applications)
        if (app.processID == getpid()) [own addObject:app];
    return [[SCContentFilter alloc] initWithDisplay:display excludingApplications:own exceptingWindows:@[]];
}
float display_scale(CGDirectDisplayID id) {
    const auto mode = CGDisplayCopyDisplayMode(id);
    if (!mode) return 1;
    const auto points = CGDisplayModeGetWidth(mode), pixels = CGDisplayModeGetPixelWidth(mode);
    CGDisplayModeRelease(mode);
    return points ? static_cast<float>(pixels) / static_cast<float>(points) : 1;
}
// The display with this number, or the one that shows the largest part of the area, or the main display.
SCDisplay * find_display(SCShareableContent * content, uint32_t id, Rect r) {
    SCDisplay * best = nil;
    float       most = 0;
    for (SCDisplay * d in content.displays) {
        if (d.displayID == id) return d;
        const float a = area(from_cg(d.frame).intersect(r));
        if (a > most || (!best && d.displayID == CGMainDisplayID())) best = d, most = a;
    }
    return id ? nil : best ?: content.displays.firstObject;
}

}  // namespace

Task<Result<Picture>> take_picture(ShotTarget target, bool scale_1x) {
    SCShareableContent * const content = co_await shareable_content(5s);
    if (!content) co_return fail("macOS did not list the screens");
    SCContentFilter * filter;
    SCDisplay *       display;
    Size              points;
    Rect              source;
    if (target.window) {
        SCWindow * window = nil;
        for (SCWindow * w in content.windows)
            if (w.windowID == target.window) window = w;
        if (!window || window.owningApplication.processID == getpid() || CGRectIsEmpty(window.frame)) co_return fail("the window is gone");
        display = find_display(content, 0, from_cg(window.frame));
        filter  = [[SCContentFilter alloc] initWithDesktopIndependentWindow:window];
        points  = from_cg(window.frame).size();
    } else {
        display = find_display(content, target.display, target.area);
        if (!display) co_return fail("the screen is gone");
        const Rect frame = from_cg(display.frame);
        if (!target.area.empty()) {
            source = target.area.intersect(frame).moved(-frame.x, -frame.y);
            if (source.empty()) co_return fail("the area is not on a screen");
        }
        filter = without_this_app(display, content);
        points = source.empty() ? frame.size() : source.size();
    }
    const float     scale = scale_1x || !display ? 1 : display_scale(display.displayID);
    const ui::Image image = co_await render(filter, { points.w * scale, points.h * scale }, source, 5s);
    if (!image) co_return fail("macOS did not give a picture");
    co_return Picture{ image, scale };
}

Task<std::vector<FrozenScreen>> freeze_screens() {
    std::vector<FrozenScreen>     out;
    std::vector<Later<ui::Image>> pictures;  // All screens at the same time.
    SCShareableContent * const    content = co_await shareable_content(2s);
    for (SCDisplay * display in content.displays) {
        const Rect  frame = from_cg(display.frame);
        const float scale = display_scale(display.displayID);
        out.push_back({ .display = display.displayID, .frame = frame, .image = {} });
        pictures.push_back(render(without_this_app(display, content), { frame.w * scale, frame.h * scale }, {}, 2s));
    }
    for (size_t i = 0; i < out.size(); ++i) out[i].image = co_await pictures[i];
    std::erase_if(out, [](const FrozenScreen & s) { return !s.image; });
    co_return out;
}

Result<Picture> crop(std::span<const FrozenScreen> screens, const ShotTarget & target, bool scale_1x) {
    if (target.window) return fail("a window needs its own picture");
    const FrozenScreen * best = nullptr;
    for (const FrozenScreen & s : screens) {
        if (s.display == target.display) { best = &s; break; }
        if (!target.display && area(s.frame.intersect(target.area)) > (best ? area(best->frame.intersect(target.area)) : 0)) best = &s;
    }
    if (!best || !best->image || best->frame.empty()) return fail("no picture of the screen");
    const Size  pixels = best->image.pixels();
    const float scale  = pixels.w / best->frame.w;
    Rect        source{ 0, 0, pixels.w, pixels.h };
    if (!target.area.empty()) {
        // Whole pixels, and at least one.
        const auto span = [scale](float start, float length, float origin, float limit) -> std::pair<float, float> {
            const float from = std::clamp(std::round((start - origin) * scale), 0.f, limit), to = std::clamp(std::round((start + length - origin) * scale), 0.f, limit);
            if (to > from) return { from, to - from };
            return { std::clamp(std::floor((start - origin) * scale), 0.f, limit - 1), 1 };
        };
        if (!target.area.touches(best->frame)) return fail("the area is not on the screen");
        const auto [x, w] = span(target.area.x, target.area.w, best->frame.x, pixels.w);
        const auto [y, h] = span(target.area.y, target.area.h, best->frame.y, pixels.h);
        source            = { x, y, w, h };
    }
    const Cf<CGImageRef> part(CGImageCreateWithImageInRect(best->image.cg(), to_cg(source)));
    if (!part) return fail("the area is not on the screen");
    const ui::Image image(part.get());
    if (!scale_1x || scale <= 1) return Picture{ image, scale };
    const Size size{ std::max(std::round(source.w / scale), 1.f), std::max(std::round(source.h / scale), 1.f) };
    return Picture{ Bitmap::draw(static_cast<int>(size.w), static_cast<int>(size.h), [&](ui::Canvas & c) { c.image({ 0, 0, size.w, size.h }, image, 0, ui::Fit::stretch); }).image(), 1 };
}

Result<std::string> encode(const Picture & picture, ImageFormat format, int quality) {
    if (!picture.image) return fail("no picture");
    NSMutableData * const           data = [NSMutableData new];
    UTType * const                  type = format == ImageFormat::jpeg ? UTTypeJPEG : UTTypePNG;
    const Cf<CGImageDestinationRef> file(CGImageDestinationCreateWithData((__bridge CFMutableDataRef)data, (__bridge CFStringRef)type.identifier, 1, nullptr));
    if (!file) return fail("cannot write {} data", str(type.preferredFilenameExtension));
    const NSNumber * const dpi = @(72 * picture.scale);
    CGImageDestinationAddImage(file.get(), picture.image.cg(), (__bridge CFDictionaryRef)@{
        (__bridge NSString *)kCGImagePropertyDPIWidth : dpi,
        (__bridge NSString *)kCGImagePropertyDPIHeight : dpi,
        (__bridge NSString *)kCGImageDestinationLossyCompressionQuality : @(std::clamp(quality, 10, 100) / 100.0),
    });
    if (!CGImageDestinationFinalize(file.get())) return fail("cannot write {} data", str(type.preferredFilenameExtension));
    return std::string(static_cast<const char *>(data.bytes), data.length);
}

Result<ui::Image> load_picture(const std::string & path) {
    constexpr int64_t kMaxBytes = 256 << 20, kMaxSide = 16384;
    const Fd          file(::open(path.c_str(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC));
    struct stat       st{};
    if (!file || ::fstat(file.fd, &st) != 0) return os_error("open", path);
    if (!S_ISREG(st.st_mode) || st.st_size > kMaxBytes || path.contains('\0')) return fail("{} is not a picture", path);
    NSData * const             data = [[[NSFileHandle alloc] initWithFileDescriptor:file.fd] readDataUpToLength:kMaxBytes error:nil];
    const Cf<CGImageSourceRef> source(CGImageSourceCreateWithData((__bridge CFDataRef)(data ?: NSData.data), nullptr));
    NSDictionary * const       info  = source ? CFBridgingRelease(CGImageSourceCopyPropertiesAtIndex(source.get(), 0, nullptr)) : nil;
    const auto                 width = [info[(__bridge NSString *)kCGImagePropertyPixelWidth] longLongValue], height = [info[(__bridge NSString *)kCGImagePropertyPixelHeight] longLongValue];
    // A small file can have a very large picture, so the size comes before the pixels.
    if (std::min(width, height) < 1 || std::max(width, height) > kMaxSide) return fail("{} is not a picture", path);
    const Cf<CGImageRef> image(CGImageSourceCreateThumbnailAtIndex(source.get(), 0, (__bridge CFDictionaryRef)@{
        (__bridge NSString *)kCGImageSourceCreateThumbnailFromImageAlways : @YES,
        (__bridge NSString *)kCGImageSourceCreateThumbnailWithTransform : @YES,  // A camera stores how it was turned.
        (__bridge NSString *)kCGImageSourceThumbnailMaxPixelSize : @(std::max(width, height)),
    }));
    if (!image) return fail("{} is not a picture", path);
    return ui::Image(image.get());
}

Task<Result<std::string>> read_text(ui::Image image) {
    if (!image) co_return fail("no picture");
    co_await background();
    std::string out;
    NSError *   error = nil;
    @autoreleasepool {
        VNRecognizeTextRequest * const request = [VNRecognizeTextRequest new];
        request.recognitionLevel       = VNRequestTextRecognitionLevelAccurate;
        request.usesLanguageCorrection = YES;
        if ([[[VNImageRequestHandler alloc] initWithCGImage:image.cg() options:@{}] performRequests:@[ request ] error:&error]) {
            for (VNRecognizedTextObservation * line in request.results)
                if (NSString * const text = [line topCandidates:1].firstObject.string; text.length) out += (out.empty() ? "" : "\n") + str(text);
            error = nil;
        }
    }
    co_await main_thread();
    if (error) co_return fail("{}", str(error));
    co_return out;
}

std::vector<OpenWindow> open_windows() {
    std::vector<OpenWindow> out;
    NSArray<NSDictionary *> * const list = CFBridgingRelease(CGWindowListCopyWindowInfo(kCGWindowListOptionOnScreenOnly | kCGWindowListExcludeDesktopElements, kCGNullWindowID));
    for (NSDictionary * w in list) {
        const auto number = [&](CFStringRef key) { return [w[(__bridge NSString *)key] doubleValue]; };
        CGRect     frame;
        if (number(kCGWindowOwnerPID) == getpid() || number(kCGWindowLayer) != 0 || number(kCGWindowAlpha) <= 0.01) continue;
        if (!CGRectMakeWithDictionaryRepresentation((__bridge CFDictionaryRef)w[(__bridge NSString *)kCGWindowBounds], &frame) || frame.size.width < 4 || frame.size.height < 4) continue;
        const auto id = static_cast<uint32_t>(number(kCGWindowNumber));
        NSString * const name = w[(__bridge NSString *)kCGWindowName], * const owner = w[(__bridge NSString *)kCGWindowOwnerName];
        if (id) out.push_back({ id, str(name.length ? name : owner.length ? owner : @"Window"), from_cg(frame) });
    }
    return out;
}

}  // namespace cex
