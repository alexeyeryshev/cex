#include "ink_window.hpp"

#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>

#include <numbers>

#include "../base/cf.hpp"
#include "../recording/stream.hpp"
#include "watch.hpp"

// The window has no picture of its own: one for a large screen needs 59 MB. Each shape is a layer.
@interface CexInkView : NSView {
  @public
    std::function<void()> frame;
    NSCursor *            cursor;  // While the view takes the mouse.
}
@end
@implementation CexInkView
- (BOOL)isFlipped {
    return YES;
}
- (BOOL)acceptsFirstMouse:(NSEvent *)event {
    return YES;
}
- (void)resetCursorRects {
    if (cursor) [self addCursorRect:self.bounds cursor:cursor];
}
- (void)step:(CADisplayLink *)link {
    if (frame) frame();
}
@end

namespace cex::annotate {
namespace {

using namespace std::chrono_literals;
using ui::Path, ui::Point;

NSCursor * pen_cursor() {
    const ui::Image picture = ui::Image::draw({ 32, 32 }, 4, [](ui::Canvas & c) {
        constexpr float kQuarter = std::numbers::pi_v<float> / 4, kSide = 3.1f * 0.7071f;
        const Point     tip{ 3.5f, 28.5f }, collar{ 7.2f, 24.8f }, tail{ 26.2f, 5.8f };
        const Point     low{ collar.x + kSide, collar.y + kSide }, high{ collar.x - kSide, collar.y - kSide };
        const auto      barrel = [&](Path && p) { return std::move(p.line(low).arc(tail, 3.1f, kQuarter, -3 * kQuarter, false).line(high).close()); };
        c.stroke(barrel(std::move(Path().move(tip))), ui::gray(255, 0.95f), { .width = 2.2f });
        c.fill(barrel(std::move(Path().move(high))), ui::rgb(0x161618));
        c.fill(Path().move(tip).line(low).line(high).close(), kPenColor);
    });
    return [[NSCursor alloc] initWithImage:[[NSImage alloc] initWithCGImage:picture.cg() size:NSMakeSize(32, 32)] hotSpot:NSMakePoint(3.5, 28.5)];
}

// The light at the edges tells that the capture runs. It is the shadow of a frame around the screen. All parts of an edge are
// the same, so a small picture is enough: its middle stretches. Core Animation fades it.
CALayer * edge_light(ui::Rect area, float scale) {
    constexpr float side = 81;
    const ui::Image tile = ui::Image::draw({ side, side }, scale, [](ui::Canvas & c) {
        const auto shadow = c.shadow({ ui::fade(kPenColor, 0.72f), 14 });
        c.stroke(Path().rect({ -10, -10, side + 20, side + 20 }), kPenColor, { .width = 20, .round = false });
    });
    CALayer * const light = [CALayer layer];
    light.frame           = CGRectMake(0, 0, area.w, area.h);
    light.contents        = (__bridge id)tile.cg();
    light.contentsScale   = scale;
    light.contentsCenter  = CGRectMake(0.5, 0.5, 0, 0);
    light.opacity         = 0;
    CAKeyframeAnimation * const fade = [CAKeyframeAnimation animationWithKeyPath:@"opacity"];
    CAMediaTimingFunction * const smooth = [CAMediaTimingFunction functionWithControlPoints:1 / 3.f:0:2 / 3.f:1];
    fade.values          = @[ @0, @1, @1, @0 ];
    fade.keyTimes        = @[ @0, @(120 / 1100.), @(350 / 1100.), @1 ];
    fade.timingFunctions = @[ smooth, smooth, smooth ];
    fade.duration        = 1.1;
    [light addAnimation:fade forKey:@"fade"];
    return light;
}

// Shows the shapes, one layer for each. A layer that did not change costs nothing.
void show_shapes(CALayer * parent, NSMutableArray<CAShapeLayer *> * layers, const std::vector<Shape> & shapes) {
    [CATransaction begin];
    [CATransaction setDisableActions:YES];
    while (layers.count < shapes.size()) {
        CAShapeLayer * const layer = [CAShapeLayer layer];
        layer.contentsScale        = parent.contentsScale;
        [parent addSublayer:layer];
        [layers addObject:layer];
    }
    for (size_t i = 0; i < layers.count; ++i) {
        CAShapeLayer * const layer = layers[i];
        const CGPathRef      path  = i < shapes.size() ? shapes[i].path.cg() : nullptr;
        if (layer.path != path) layer.path = path;
        if (!path) continue;
        const ui::Color c = shapes[i].color;
        const CGFloat   parts[] = { c.r, c.g, c.b, 1 };
        const Cf<CGColorSpaceRef> space(CGColorSpaceCreateWithName(kCGColorSpaceSRGB));
        const Cf<CGColorRef>      color(CGColorCreate(space.get(), parts));
        if (!CGColorEqualToColor(layer.fillColor, color.get())) layer.fillColor = color.get();
        layer.opacity = c.a;
    }
    [CATransaction commit];
}

}  // namespace

struct InkWindow::Impl {
    InkWindow &                     owner;
    Pen &                           pen;
    Options                         options;
    Fn<int64_t()>                   now;
    std::unique_ptr<ui::Window>     window;
    CexInkView *                    view;
    NSMutableArray<CAShapeLayer *> * layers = [NSMutableArray new];
    CADisplayLink *                 link;
    Pen::Mode                       mode;
    bool                            visible = false;  // The last frame had shapes.

    Impl(InkWindow & w, Pen & p, const Options & o, Fn<int64_t()> clock) : owner(w), pen(p), options(o), now(std::move(clock)) {
        window = std::make_unique<ui::Window>(ui::WindowOptions{ .kind = ui::WindowOptions::Kind::panel, .title = std::string(kDrawingWindow), .frame = o.area, .clear = true,
                                                                 .shadow = false, .takes_keys = false, .above = ui::kAboveMenus + 8, .ignores_mouse = true, .hidden_in_captures = !o.in_movie },
                                              [](ui::Ui &) {});
        view                    = [[CexInkView alloc] initWithFrame:NSMakeRect(0, 0, o.area.w, o.area.h)];
        view->frame             = [this] { step(); };
        view.wantsLayer         = YES;
        NSWindow * const native = window->native();
        native.contentView      = view;
        native.collectionBehavior |= NSWindowCollectionBehaviorStationary;
        view.layer.contentsScale = native.backingScaleFactor;
        if (!o.in_movie) [view.layer addSublayer:edge_light(o.area, static_cast<float>(native.backingScaleFactor))];
        window->show(false);
        link        = [view displayLinkWithTarget:view selector:@selector(step:)];
        link.paused = YES;
        [link addToRunLoop:NSRunLoop.mainRunLoop forMode:NSRunLoopCommonModes];
        refresh();
    }
    ~Impl() {
        [link invalidate];
        view->frame = nullptr;
        if (mode.locked) window->set_ignores_mouse(true), window->take_keys(false);
        if (options.in_movie) return;
        show_shapes(view.layer, layers, pen.shapes(now()));  // Nothing, if the user discards the capture.
        window->set_alpha(0, 120ms);
        after(150ms, [w = std::move(window)] {});
    }

    void refresh() {
        const Pen::Mode now_mode = pen.mode(), before = std::exchange(mode, now_mode);
        if (now_mode.locked != before.locked) {
            view->cursor = now_mode.locked ? pen_cursor() : nil;
            window->set_ignores_mouse(!now_mode.locked);
            window->take_keys(now_mode.locked);  // For Escape.
            [window->native() invalidateCursorRectsForView:view];
        }
        link.paused = !(now_mode.held || pen.moves() || visible);
        if (now_mode != before) owner.changed();
    }
    void step() {
        const int64_t t = now();
        pen.modifiers(held_modifiers(), t);
        pen.move(ui::screen_pointer() - Point{ options.area.x, options.area.y }, t);
        const auto shapes = pen.shapes(t);
        show_shapes(view.layer, layers, shapes);
        visible = !shapes.empty();
        refresh();
    }
};

InkWindow::InkWindow(Pen & pen, const Options & options, Fn<int64_t()> now) : impl_(std::make_unique<Impl>(*this, pen, options, std::move(now))) {}
InkWindow::~InkWindow() = default;
void InkWindow::refresh() { impl_->refresh(); }

bool RecordingInk::open(ui::Rect area, Fn<void()> closed) {
    if (area.empty()) area = ui::screen_at(ui::screen_pointer()).frame;
    pen_.emplace(area.size(), held_modifiers(), InkLife{ 1800, 800 });
    pen_->lock(true, 0);
    window_ = std::make_shared<InkWindow>(*pen_, InkWindow::Options{ area, true }, now_ms);
    closed_ = std::move(closed);
    user_   = watch_user([this, area](ui::Event e) {
        if (e.kind == ui::Event::Kind::key && e.key == key::escape) {
            // The window must not go away during its own event.
            on_main([this, open = std::weak_ptr(window_)] {
                if (!open.expired()) close(), std::exchange(closed_, {})();
            });
            return true;
        }
        e.at = e.at - Point{ area.x, area.y };
        pen_->handle(e, now_ms()), window_->refresh();
        return false;
    });
    return true;
}

}  // namespace cex::annotate
