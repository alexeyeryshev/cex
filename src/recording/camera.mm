#include "camera.hpp"

#include "../base/apple.h"
#include "../ui/window.hpp"
#include "stream.hpp"

#import <AVFoundation/AVFoundation.h>
#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>

namespace cex {
namespace {

constexpr float kInset = 48;  // From the lower left corner of the screen.

AVAuthorizationStatus access() { return [AVCaptureDevice authorizationStatusForMediaType:AVMediaTypeVideo]; }

}  // namespace

CameraShape camera_shape(CameraFrame frame, float size) {
    size = std::clamp(size, 64.f, 600.f);
    if (frame == CameraFrame::portrait) return { { std::round(size * 0.78f), std::round(size * 1.12f) }, 24 };
    return { { std::round(size), std::round(size) }, frame == CameraFrame::circle ? std::round(size) / 2 : 24 };
}

ui::Rect dragged_frame(ui::Rect inner, ui::Size window, ui::Point grab, ui::Point pointer, ui::Rect screen, float edge) {
    const ui::Rect room = screen.inset(edge);
    const ui::Point at  = pointer - grab;
    const auto      fit = [](float v, float low, float high) { return std::round(std::clamp(v, low, std::max(low, high))); };
    return { fit(at.x, room.x - inner.x, room.right() - inner.right()), fit(at.y, room.y - inner.y, room.bottom() - inner.bottom()), window.w, window.h };
}

std::vector<Camera> cameras() {
    if (!CameraPicture::available() || access() == AVAuthorizationStatusDenied || access() == AVAuthorizationStatusRestricted) return {};
    AVCaptureDeviceDiscoverySession * const all = [AVCaptureDeviceDiscoverySession discoverySessionWithDeviceTypes:@[ AVCaptureDeviceTypeBuiltInWideAngleCamera, AVCaptureDeviceTypeExternal ]
                                                                                                          mediaType:AVMediaTypeVideo
                                                                                                           position:AVCaptureDevicePositionUnspecified];
    std::vector<Camera> out;
    for (AVCaptureDevice * d in all.devices) out.push_back({ str(d.uniqueID), str(d.localizedName) });
    return out;
}

struct CameraPicture::Picture {
    CameraFrame                  frame = CameraFrame::circle;
    std::string                  camera;
    std::optional<ui::Point>     place;  // Where the user put it.
    AVCaptureVideoPreviewLayer * layer = [AVCaptureVideoPreviewLayer new];
    std::unique_ptr<ui::Window>  window;

    Picture() {
        window = std::make_unique<ui::Window>(ui::WindowOptions{ .kind = ui::WindowOptions::Kind::panel, .title = std::string(kCameraWindow), .size = { 180, 180 }, .clear = true, .takes_keys = false },
                                              [this](ui::Ui & ui) {
                                                  const ui::Touch t = ui.touch(ui.bounds(), { .label = "Camera", .role = "image" });
                                                  if (!t.dragging) return;
                                                  const ui::Point pointer = ui::screen_pointer();
                                                  const ui::Rect  to      = dragged_frame(ui.bounds(), ui.size(), t.start, pointer, ui::screen_at(pointer).frame);
                                                  place                   = { to.x, to.y };
                                                  window->set_frame(to);
                                              });
        window->native().level = NSFloatingWindowLevel;
        CALayer * const back   = window->content().layer;
        back.masksToBounds     = YES;
        back.borderWidth       = 0.5;
        back.borderColor       = [NSColor colorWithWhite:1 alpha:0.30].CGColor;
        back.backgroundColor   = [NSColor colorWithSRGBRed:10 / 255.0 green:10 / 255.0 blue:16 / 255.0 alpha:1].CGColor;
        layer.videoGravity     = AVLayerVideoGravityResizeAspectFill;
        layer.transform        = CATransform3DMakeScale(-1, 1, 1);  // Like a mirror.
        [back addSublayer:layer];
    }
    ~Picture() {
        AVCaptureSession * const session = layer.session;
        layer.session                    = nil;
        in_background([session] { [session stopRunning]; });
    }
    void arrange() {
        const CameraShape shape  = camera_shape(frame);
        const ui::Rect    screen = ui::screen_at(place.value_or(ui::Point{})).visible;
        const ui::Point   at     = place.value_or(ui::Point{ screen.x + kInset, screen.bottom() - kInset - shape.size.h });
        window->set_frame(dragged_frame({ 0, 0, shape.size.w, shape.size.h }, shape.size, {}, at, screen));
        [CATransaction begin];
        CATransaction.disableActions = YES;
        CALayer * const back = window->content().layer;
        back.cornerRadius    = shape.radius;
        back.cornerCurve     = frame == CameraFrame::circle ? kCACornerCurveCircular : kCACornerCurveContinuous;
        layer.bounds         = CGRectMake(0, 0, shape.size.w, shape.size.h);
        layer.position       = CGPointMake(shape.size.w / 2, shape.size.h / 2);
        [CATransaction commit];
        [window->native() invalidateShadow];
    }
};

CameraPicture::CameraPicture()  = default;
CameraPicture::~CameraPicture() = default;

bool CameraPicture::available() { return [[NSBundle.mainBundle objectForInfoDictionaryKey:@"NSCameraUsageDescription"] length] > 0; }

bool CameraPicture::show(CameraFrame frame, const std::string & camera) {
    if (!available()) return false;
    if (access() == AVAuthorizationStatusNotDetermined && !std::exchange(asked_, true)) [AVCaptureDevice requestAccessForMediaType:AVMediaTypeVideo completionHandler:^(BOOL) {}];
    if (access() != AVAuthorizationStatusAuthorized) return false;
    const bool other = !picture_ || picture_->camera != camera;
    if (!picture_) picture_ = std::make_shared<Picture>();
    picture_->frame  = frame;
    picture_->camera = camera;
    picture_->arrange();
    if (other) start(open(camera));
    return true;
}
void CameraPicture::hide() { picture_.reset(); }

Task<> CameraPicture::open(std::string camera) {
    const auto                   alive = alive_.weak();
    const std::weak_ptr<Picture> weak  = picture_;
    co_await background();  // The start of a camera takes up to a second.
    AVCaptureDevice *            device  = camera.empty() ? nil : [AVCaptureDevice deviceWithUniqueID:ns(camera)];
    if (!device) device = [AVCaptureDevice defaultDeviceWithMediaType:AVMediaTypeVideo];
    AVCaptureDeviceInput * const input   = device ? [AVCaptureDeviceInput deviceInputWithDevice:device error:nil] : nil;
    AVCaptureSession * const     session = [AVCaptureSession new];
    if ([session canSetSessionPreset:AVCaptureSessionPreset640x480]) session.sessionPreset = AVCaptureSessionPreset640x480;
    const bool works = input && [session canAddInput:input];
    if (works) [session addInput:input], [session startRunning];
    co_await main_thread();
    const auto picture = weak.lock();
    if (alive.expired() || !picture || picture->camera != camera) {
        in_background([session] { [session stopRunning]; });
    } else if (!works) {
        hide();
        if (lost) lost();
    } else {
        AVCaptureSession * const old = picture->layer.session;
        picture->layer.session       = session;
        if (old) in_background([old] { [old stopRunning]; });
        if (picture->window->visible()) co_return;
        // The window comes out of its middle, and only when there is a picture.
        picture->window->show(false);
        CASpringAnimation * const grow = [CASpringAnimation animationWithKeyPath:@"transform.scale"];
        grow.stiffness = 305, grow.damping = 27, grow.fromValue = @0.86, grow.duration = std::min(grow.settlingDuration, 1.2);
        if (!ui::reduce_motion()) [picture->window->content().layer addAnimation:grow forKey:@"grow"];
        if (shown) shown();
    }
}

}  // namespace cex
