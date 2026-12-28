#include "stream.hpp"

#include "../base/apple.h"
#include "../base/log.hpp"
#include "../ui/window.hpp"

#import <AVFoundation/AVFoundation.h>
#import <AppKit/AppKit.h>
#import <Carbon/Carbon.h>
#import <ScreenCaptureKit/ScreenCaptureKit.h>

using cex::Fn, cex::Error, cex::rec::Track;

@interface CexStreamOutput : NSObject <SCStreamOutput, SCStreamDelegate> {
  @public
    Fn<void(Track, CMSampleBufferRef)> sample;
    Fn<void(Error)>                    stopped;
}
@end
@implementation CexStreamOutput
- (void)stream:(SCStream *)stream didOutputSampleBuffer:(CMSampleBufferRef)buffer ofType:(SCStreamOutputType)type {
    if (type != SCStreamOutputTypeScreen) return sample(type == SCStreamOutputTypeAudio ? Track::system : Track::microphone, buffer);
    // ScreenCaptureKit also sends buffers without a picture, for example while nothing moves.
    NSArray<NSDictionary *> * const info   = (__bridge NSArray *)CMSampleBufferGetSampleAttachmentsArray(buffer, false);
    NSNumber * const                status = info.firstObject[SCStreamFrameInfoStatus];
    if (status && (status.integerValue == SCFrameStatusComplete || status.integerValue == SCFrameStatusStarted) && CMSampleBufferGetImageBuffer(buffer)) sample(Track::video, buffer);
}
- (void)stream:(SCStream *)stream didStopWithError:(NSError *)error {
    stopped(Error{ std::format("Screen capture stopped unexpectedly: {}", cex::str(error)) });
}
@end

namespace cex::rec {
namespace {

ui::Rect rect(CGRect r) { return { static_cast<float>(r.origin.x), static_cast<float>(r.origin.y), static_cast<float>(r.size.width), static_cast<float>(r.size.height) }; }

void                       run(Task<> task) { start(std::move(task)); }  // The stream has another `start`.
Task<SCShareableContent *> shareable_content() {
    const Later<SCShareableContent *> later;
    [SCShareableContent getShareableContentWithCompletionHandler:^(SCShareableContent * c, NSError *) { later.send(c); }];
    co_return co_await later;
}

// What a movie of a display shows: everything except this app, and also not the windows that this app opens later. Since
// macOS 15.4, `NSWindowSharingNone` alone does not hide a window from ScreenCaptureKit.
struct View {
    SCContentFilter * filter   = nil;
    bool              complete = false;  // macOS knows this app, and also its windows that belong into the movie.
};
View view_of(SCDisplay * display, SCShareableContent * content) {
    std::vector<CGWindowID> shown;
    for (NSWindow * w in NSApp.windows)  // A window that was never open has no number.
        if (const auto title = str(w.title); w.windowNumber > 0 && w.sharingType != NSWindowSharingNone && (title == kCameraWindow || title == kDrawingWindow))
            shown.push_back(static_cast<CGWindowID>(w.windowNumber));
    NSMutableArray<SCRunningApplication *> * const apps    = [NSMutableArray new];
    NSMutableArray<SCWindow *> * const             windows = [NSMutableArray new];
    for (SCRunningApplication * app in content.applications)
        if (app.processID == getpid()) [apps addObject:app];
    for (SCWindow * w in content.windows)
        if (apps.count && std::ranges::contains(shown, w.windowID)) [windows addObject:w];
    return { [[SCContentFilter alloc] initWithDisplay:display excludingApplications:apps exceptingWindows:windows], apps.count && windows.count == shown.size() };
}

class ScreenStream final : public Stream {
  public:
    Task<Result<Source>> find(const RecordingTarget & target, const RecordingOptions & options) override {
        if (!CGPreflightScreenCaptureAccess()) co_return fail("Screen Recording permission is not granted");
        SCShareableContent * const content = co_await shareable_content();
        if (!content) co_return fail("Failed to list shareable content");
        const Result<ui::Rect> area = target.window ? take_window(target, content) : take_display(target, content);
        if (!area) co_return std::unexpected(area.error());

        const float    scale = options.scale_1x ? 1 : std::max(filter_.pointPixelScale, 1.f);
        const ui::Size from  = part_.empty() ? rect(filter_.contentRect).size() : part_.size();
        co_return Source{ *area, { static_cast<int>(std::lround(from.w * scale)), static_cast<int>(std::lround(from.h * scale)) },
                          options.microphone && [AVCaptureDevice authorizationStatusForMediaType:AVMediaTypeAudio] == AVAuthorizationStatusAuthorized };
    }

    Task<Result<>> start(const RecordingOptions & o, Pixels size, Fn<void(Track, CMSampleBufferRef)> sample, Fn<void(Error)> stopped) override {
        SCStreamConfiguration * const c = [SCStreamConfiguration new];
        c.width                       = static_cast<size_t>(size.w);
        c.height                      = static_cast<size_t>(size.h);
        c.minimumFrameInterval        = CMTimeMake(1, o.frame_rate);
        c.pixelFormat                 = kCVPixelFormatType_32BGRA;
        c.colorSpaceName              = kCGColorSpaceSRGB;
        c.queueDepth                  = 6;
        c.showsCursor                 = YES;
        c.scalesToFit                 = YES;
        c.ignoreShadowsSingleWindow   = YES;
        c.capturesAudio               = o.system_audio;
        c.excludesCurrentProcessAudio = YES;
        c.sampleRate                  = 48000;
        c.channelCount                = 2;
        c.captureMicrophone           = o.microphone;
        if (o.microphone && [[AVCaptureDevice deviceWithUniqueID:ns(o.microphone_uid)] hasMediaType:AVMediaTypeAudio]) c.microphoneCaptureDeviceID = ns(o.microphone_uid);
        if (!part_.empty()) c.sourceRect = CGRectMake(part_.x, part_.y, part_.w, part_.h);

        output_          = [CexStreamOutput new];
        output_->sample  = std::move(sample);
        output_->stopped = std::move(stopped);
        stream_          = [[SCStream alloc] initWithFilter:filter_ configuration:c delegate:output_];
        const dispatch_queue_t queue = dispatch_queue_create("cex.recording", dispatch_queue_attr_make_with_autorelease_frequency(DISPATCH_QUEUE_SERIAL, DISPATCH_AUTORELEASE_FREQUENCY_WORK_ITEM));
        const std::pair<bool, SCStreamOutputType> outputs[] = { { true, SCStreamOutputTypeScreen }, { o.system_audio, SCStreamOutputTypeAudio }, { o.microphone, SCStreamOutputTypeMicrophone } };
        NSError *                                 error     = nil;
        for (const auto & [on, type] : outputs)
            if (on && !error) [stream_ addStreamOutput:output_ type:type sampleHandlerQueue:queue error:&error];
        if (!error) {
            const Later<NSError *> started;
            [stream_ startCaptureWithCompletionHandler:^(NSError * e) { started.send(e); }];
            error = co_await started;
        }
        if (!error) co_return Result<>();
        stream_ = nil;
        co_return fail("Failed to start screen capture: {}", str(error));
    }

    void show_windows() override {
        if (stream_ && display_) run(show_windows(stream_, display_));
    }

    void stop() override {
        if (!stream_) return;
        const dispatch_semaphore_t done = dispatch_semaphore_create(0);
        [std::exchange(stream_, nil) stopCaptureWithCompletionHandler:^(NSError *) { dispatch_semaphore_signal(done); }];
        dispatch_semaphore_wait(done, dispatch_time(DISPATCH_TIME_NOW, 5 * NSEC_PER_SEC));
    }

  private:
    Result<ui::Rect> take_window(const RecordingTarget & target, SCShareableContent * content) {
        for (SCWindow * w in content.windows)
            if (w.windowID == target.window && w.owningApplication.processID != getpid()) return filter_ = [[SCContentFilter alloc] initWithDesktopIndependentWindow:w], rect(w.frame);
        return fail("Target window not found");
    }
    Result<ui::Rect> take_display(const RecordingTarget & target, SCShareableContent * content) {
        const bool     full    = target.area.empty();
        const uint32_t id      = target.display ? target.display : full ? CGMainDisplayID() : 0;
        SCDisplay *    display = nil;
        float          most    = 0;
        for (SCDisplay * d in content.displays) {
            const ui::Rect shared = rect(d.frame).intersect(target.area);
            if (id ? d.displayID == id : shared.w * shared.h > most) display = d, most = shared.w * shared.h;
        }
        if (!display) return fail("Target display not found{}", full ? "" : " for recording area");
        const ui::Rect frame = rect(display.frame), area = full ? frame : frame.intersect(target.area);
        if (area.empty()) return fail("Recording area is outside the target display");
        filter_  = view_of(display, content).filter;
        display_ = display.displayID;
        if (!full) part_ = area.moved(-frame.x, -frame.y);
        return area;
    }
    // A new window needs a moment until it is in the list of macOS. The stream can end during this work.
    static Task<> show_windows(SCStream * stream, CGDirectDisplayID id) {
        for (int i = 0; i < 5; ++i) {
            SCShareableContent * const content = co_await shareable_content();
            View                       view;
            for (SCDisplay * d in content.displays)
                if (d.displayID == id) view = view_of(d, content);
            if (view.filter) [stream updateContentFilter:view.filter completionHandler:^(NSError * e) { if (e) log("recording: the windows did not change: {}", str(e)); }];
            if (view.complete) co_return;
            co_await sleep(100ms);
        }
    }

    CGDirectDisplayID display_ = 0;    // 0: the movie shows one window.
    SCContentFilter * filter_ = nil;
    ui::Rect          part_;  // Relative to the display. Empty: everything.
    SCStream *        stream_ = nil;
    CexStreamOutput * output_ = nil;
};

}  // namespace

std::unique_ptr<Stream> screen_stream() { return std::make_unique<ScreenStream>(); }

Subscription watch_input(bool clicks, bool shortcuts, Fn<void(LayerEvent)> f) {
    const NSEventMask mask = (clicks ? NSEventMaskLeftMouseDown | NSEventMaskRightMouseDown : 0) | (shortcuts ? NSEventMaskKeyDown : 0);
    if (!mask) return {};
    auto     report  = std::make_shared<Fn<void(LayerEvent)>>(std::move(f));
    const id monitor = [NSEvent addGlobalMonitorForEventsMatchingMask:mask handler:^(NSEvent * e) {
        if (e.type != NSEventTypeKeyDown) return (*report)({ .kind = e.type == NSEventTypeRightMouseDown ? LayerEvent::Kind::right_click : LayerEvent::Kind::click, .at = ui::screen_pointer() });
        if (e.isARepeat || IsSecureEventInputEnabled()) return;
        if (auto label = shortcut_label(e.keyCode, mods_from_flags(e.modifierFlags)); !label.empty()) (*report)({ .kind = LayerEvent::Kind::key, .label = std::move(label) });
    }];
    return Subscription(std::shared_ptr<void>(nullptr, [monitor](void *) {
        if (monitor) [NSEvent removeMonitor:monitor];
    }));
}

}  // namespace cex::rec
