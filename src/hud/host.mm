#include "host.hpp"

#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>

#include "../base/apple.h"
#include "../base/async.hpp"
#include "../base/log.hpp"

// Holds the glass, and above it the picture of Metal. The view of the window gets the clicks.
@interface CexHudLayers : NSView {
  @public
    std::function<void(double)> frame;
}
@end
@implementation CexHudLayers
- (BOOL)isFlipped {
    return YES;
}
- (NSView *)hitTest:(NSPoint)point {
    return nil;
}
- (void)step:(CADisplayLink *)link {
    frame(link.targetTimestamp);
}
@end

namespace cex::hud {
namespace {

struct NativeHost final : Host {
    struct GlassState {
        Rect     rect;
        float    alpha = 0;
        Material material;
        bool     operator==(const GlassState &) const = default;
    };
    std::unique_ptr<ui::Window> window;
    std::unique_ptr<Renderer>   renderer;
    std::string                 shaders;       // The file, or empty for the file of the app.
    CexHudLayers *              layers = nil;
    CAMetalLayer *              metal  = nil;
    NSView *                    glass  = nil;  // Before macOS 26 the picture has a plate in place of the glass.
    std::optional<GlassState>   shown;
    std::pair<bool, Controls::Button> shown_buttons;
    CADisplayLink *             link     = nil;
    id                          observer = nil;
    float                       scale    = 2;
    Sketch                      sketch;
    Alive                       alive;

    ~NativeHost() override { free(); }

    void make_window(ui::Rect frame_rect) {
        window = std::make_unique<ui::Window>(ui::WindowOptions{ .kind = ui::WindowOptions::Kind::overlay, .title = "Cex HUD", .frame = frame_rect, .resizable = false, .clear = true, .shadow = false, .takes_keys = false, .ignores_mouse = true },
                                              [this](ui::Ui & ui) { buttons(ui); });
        NSView * const content = window->content();
        layers                 = [[CexHudLayers alloc] initWithFrame:content.bounds];
        layers->frame          = [this](double time) { frame(time); };
        if (@available(macOS 26.0, *)) {
            NSGlassEffectView * const v = [NSGlassEffectView new];
            v.appearance                = [NSAppearance appearanceNamed:NSAppearanceNameVibrantDark];
            v.contentView               = [NSView new];
            v.contentView.wantsLayer    = YES;
            glass                       = v;
            [layers addSubview:glass];
        }
        NSView * const picture = [[NSView alloc] initWithFrame:layers.bounds];
        picture.layer = metal = [CAMetalLayer layer];
        picture.wantsLayer    = YES;
        [layers addSubview:picture];
        [content addSubview:layers];
        observer = [NSNotificationCenter.defaultCenter addObserverForName:NSApplicationDidChangeScreenParametersNotification object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *) { screens_changed(); }];
        // The glass shows at once. The picture follows after a moment, because macOS needs some milliseconds to start Metal.
        in_background([this, file = shaders, keep = alive.weak()] {
            auto made = Renderer::make(file);
            if (!made && !file.empty()) log("{}", made.error().message), made = Renderer::make();  // The file changed after `use`.
            on_main([this, keep, made = std::move(made)]() mutable {
                if (!made) return log("{}", made.error().message);
                if (!keep.expired() && window && !renderer) renderer = std::move(*made);
            });
        }, Qos::interactive);
    }

    void place(ui::Rect frame_rect, float s) override {
        scale = s;
        if (!window) return make_window(frame_rect);
        window->set_alpha(0);  // The next picture shows it at the new place.
        window->set_frame(frame_rect);
    }
    void draw(const Indicator & pill, const Material & material) override {
        [CATransaction begin];
        [CATransaction setDisableActions:YES];
        const bool moved = place_glass({ pill.pill(), pill.glass_alpha(), material });
        if (renderer) {
            sketch.clear();
            pill.draw(sketch, glass != nil);
            renderer->draw(sketch, metal, scale, moved);
        }
        [CATransaction commit];
        window->set_alpha(pill.alpha());
        // VoiceOver gets the buttons from a layout pass of the view.
        const auto now = std::pair{ !pill.controls.area(Controls::Button::cancel).empty(), pill.controls.right() };
        if (std::exchange(shown_buttons, now) != now) window->redraw();
    }
    bool place_glass(GlassState now) {
        // Each step of the glass costs a layout of AppKit, and nobody sees a step of a sixteenth of a point.
        for (float * const v : { &now.rect.x, &now.rect.y, &now.rect.w, &now.rect.h }) *v = std::round(*v * 16) / 16;
        if (!glass || shown == now) return false;
        if (@available(macOS 26.0, *)) {
            NSGlassEffectView * const v = static_cast<NSGlassEffectView *>(glass);
            const Rect                r = now.rect;
            v.hidden = now.alpha <= 0.005f || r.w <= 1 || r.h <= 1;
            if (!shown || shown->material != now.material) {
                v.style     = now.material.clear ? NSGlassEffectViewStyleClear : NSGlassEffectViewStyleRegular;
                v.tintColor = now.material.tint > 0 ? [NSColor colorWithSRGBRed:10 / 255. green:10 / 255. blue:16 / 255. alpha:now.material.tint] : nil;
            }
            v.frame        = NSMakeRect(r.x, r.y, r.w, r.h);
            v.cornerRadius = std::min(r.w, r.h) / 2;
            v.alphaValue   = now.alpha;
        }
        shown = now;
        return true;
    }
    void show() override {
        window->show(false);
        link = [layers displayLinkWithTarget:layers selector:@selector(step:)];
        [link addToRunLoop:NSRunLoop.mainRunLoop forMode:NSRunLoopCommonModes];
    }
    void hide() override {
        [link invalidate];
        link = nil;
        window->hide();
    }
    void free() override {
        [link invalidate];
        if (observer) [NSNotificationCenter.defaultCenter removeObserver:observer];
        link = nil, observer = nil, glass = nil, metal = nil, layers = nil;
        shown.reset(), renderer.reset(), window.reset();
    }
    void use(std::unique_ptr<Renderer> other, std::string file) override {
        shaders = std::move(file);
        if (window) renderer = std::move(other);
    }
    void take_clicks(bool on) override { window->set_ignores_mouse(!on); }
    void tap(Haptic h) override {
        constexpr NSHapticFeedbackPattern kPatterns[] = { NSHapticFeedbackPatternAlignment, NSHapticFeedbackPatternLevelChange, NSHapticFeedbackPatternGeneric };
        [NSHapticFeedbackManager.defaultPerformer performFeedbackPattern:kPatterns[size_t(h)] performanceTime:NSHapticFeedbackPerformanceTimeNow];
    }
    void announce(const std::string & text) override {
        NSAccessibilityPostNotificationWithUserInfo(window->native(), NSAccessibilityAnnouncementRequestedNotification, @{ NSAccessibilityAnnouncementKey : ns(text), NSAccessibilityPriorityKey : @(NSAccessibilityPriorityHigh) });
    }
    [[nodiscard]] ui::Point  pointer() const override { return ui::screen_pointer(); }
    [[nodiscard]] ui::Screen screen_at(ui::Point p) const override { return ui::screen_at(p); }
};

}  // namespace

std::unique_ptr<Host> make_host() { return std::make_unique<NativeHost>(); }

}  // namespace cex::hud
