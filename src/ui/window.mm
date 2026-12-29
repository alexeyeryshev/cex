#include "window.hpp"

#include "../base/apple.h"
#include "../base/async.hpp"
#include "../input/keyboard.hpp"
#include "glass.hpp"

#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

using cex::ui::Event;

namespace cex::ui {
namespace {

float main_height() { return static_cast<float>(NSScreen.screens.firstObject.frame.size.height); }
// Converts between screen points with the origin at the top left and AppKit points with the origin at the bottom left.
NSRect to_native(Rect r) { return NSMakeRect(r.x, main_height() - r.bottom(), r.w, r.h); }
Rect   from_native(NSRect r) { return { static_cast<float>(r.origin.x), main_height() - static_cast<float>(NSMaxY(r)), static_cast<float>(r.size.width), static_cast<float>(r.size.height) }; }
Rect   rect(NSRect r) { return { static_cast<float>(r.origin.x), static_cast<float>(r.origin.y), static_cast<float>(r.size.width), static_cast<float>(r.size.height) }; }

NSCursor * ns_cursor(Cursor c) {
    switch (c) {
        case Cursor::arrow: return NSCursor.arrowCursor;
        case Cursor::hand: return NSCursor.pointingHandCursor;
        case Cursor::text: return NSCursor.IBeamCursor;
        case Cursor::cross: return NSCursor.crosshairCursor;
        case Cursor::resize_x: return NSCursor.resizeLeftRightCursor;
        case Cursor::resize_y: return NSCursor.resizeUpDownCursor;
        case Cursor::grab: return NSCursor.openHandCursor;
        case Cursor::grabbing: return NSCursor.closedHandCursor;
        case Cursor::none: return [[NSCursor alloc] initWithImage:[[NSImage alloc] initWithSize:NSMakeSize(1, 1)] hotSpot:NSZeroPoint];
    }
    return NSCursor.arrowCursor;
}
NSColor * ns_color(Color c) { return [NSColor colorWithSRGBRed:c.r green:c.g blue:c.b alpha:c.a]; }
NSRect    to_view(Rect r) { return NSMakeRect(r.x, r.y, r.w, r.h); }

// The material of a pane with the view `inside` it. `set_corners` gives it its corners.
NSView * make_glass(const Glass & g, NSView * inside) {
    inside.wantsLayer          = YES;
    inside.autoresizingMask    = NSViewWidthSizable | NSViewHeightSizable;
    inside.layer.masksToBounds = YES;
    // Dark glass on a dark window needs an edge.
    inside.layer.borderWidth = g.edge ? 0.5 : 0;
    inside.layer.borderColor = ns_color(g.dark ? gray(255, 0.18f) : gray(0, 0.10f)).CGColor;
    if (@available(macOS 26.0, *)) {
        NSGlassEffectView * const v = [NSGlassEffectView new];
        v.appearance  = [NSAppearance appearanceNamed:g.dark ? NSAppearanceNameVibrantDark : NSAppearanceNameVibrantLight];
        v.style       = g.clear ? NSGlassEffectViewStyleClear : NSGlassEffectViewStyleRegular;
        v.tintColor   = g.tint.a > 0 ? ns_color(g.tint) : nil;
        v.contentView = inside;
        return v;
    }
    NSVisualEffectView * const v = [NSVisualEffectView new];
    v.appearance   = [NSAppearance appearanceNamed:g.dark ? NSAppearanceNameDarkAqua : NSAppearanceNameAqua];
    v.material     = NSVisualEffectMaterialHUDWindow;
    v.state        = NSVisualEffectStateActive;
    inside.layer.backgroundColor = ns_color(fade(g.dark ? glass::kSmoke : glass::kPaper, std::max(g.tint.a, 0.46f))).CGColor;
    [v addSubview:inside];
    return v;
}
// An island changes its corners in each frame while it comes, grows, and goes. A new pane for each of them would cost more, and it would blink.
void set_corners(NSView * pane, NSView * inside, float radius) {
    inside.layer.cornerRadius = radius;
    if (@available(macOS 26.0, *)) return void(static_cast<NSGlassEffectView *>(pane).cornerRadius = radius);
    NSImage * const mask = [NSImage imageWithSize:NSMakeSize(radius * 2 + 1, radius * 2 + 1) flipped:NO drawingHandler:^BOOL(NSRect box) {
        [[NSBezierPath bezierPathWithRoundedRect:box xRadius:radius yRadius:radius] fill];
        return YES;
    }];
    mask.capInsets    = NSEdgeInsetsMake(radius, radius, radius, radius);
    mask.resizingMode = NSImageResizingModeStretch;
    static_cast<NSVisualEffectView *>(pane).maskImage = mask;
}
// A new pane grows about its center. Glass must not fade, so only the size moves.
void grow(NSView * v, float from) {
    v.wantsLayer = YES;
    const NSSize     s     = v.bounds.size;
    const bool       corner = CGPointEqualToPoint(v.layer.anchorPoint, CGPointZero);
    CATransform3D    small = CATransform3DMakeScale(from, from, 1);
    if (corner) small = CATransform3DTranslate(small, s.width * (1 / from - 1) / 2, s.height * (1 / from - 1) / 2, 0);
    CASpringAnimation * const a = [CASpringAnimation animationWithKeyPath:@"transform"];
    a.stiffness = 305, a.damping = 27, a.fromValue = [NSValue valueWithCATransform3D:small];
    a.duration  = std::min(a.settlingDuration, 1.2);
    [v.layer addAnimation:a forKey:@"grow"];
}

}  // namespace
}  // namespace cex::ui

// Runs a C++ function for a menu item.
@interface CexMenuTarget : NSObject
@property(copy) dispatch_block_t action;
- (void)run:(id)sender;
@end
@implementation CexMenuTarget
- (void)run:(id)sender {
    // The menu closes first.
    dispatch_async(dispatch_get_main_queue(), self.action);
}
@end

@interface CexAxElement : NSAccessibilityElement
@property(copy) BOOL (^press)(void);
@end
@implementation CexAxElement
- (BOOL)accessibilityPerformPress {
    return self.press ? self.press() : NO;
}
@end

@class CexEditor;
@interface CexView : NSView <NSTextViewDelegate, NSDraggingSource> {
  @public
    std::function<BOOL(Event)>  send;
    std::function<void(NSRect)> draw;
    std::function<void()>       step;
    std::function<NSArray *()>  elements;
    std::function<void()>       layout;
    BOOL                        opaque, draggable, controlPresses;
}
@end

@interface CexWindow : NSWindow
@property BOOL takesKeys;
@end
@implementation CexWindow {
    __weak NSView * _pressed;  // The view that got the last press in the title bar.
}
- (BOOL)canBecomeKeyWindow {
    return self.takesKeys;
}
- (BOOL)canBecomeMainWindow {
    return YES;
}
// The title bar is above the content. This is the view of the content at a point there, or nil for a point below the title bar or at the window buttons.
- (NSView *)viewInTitleBar:(NSPoint)at {
    NSButton * const zoom   = [self standardWindowButton:NSWindowZoomButton];
    const bool       lights = zoom && at.x < NSMaxX([zoom convertRect:zoom.bounds toView:nil]) + 6;
    return at.y > NSMaxY(self.contentLayoutRect) && !lights ? [self.contentView hitTest:[self.contentView.superview convertPoint:at fromView:nil]] : nil;
}
- (void)sendEvent:(NSEvent *)e {
    // The content gets a press in the title bar first, and moves the window if it has no control there. AppKit does not know this press, so
    // the content also gets the end of it from here.
    const NSEventType type = e.type;
    if (type == NSEventTypeLeftMouseDown || type == NSEventTypeRightMouseDown) {
        NSView * const v = _pressed = [self viewInTitleBar:e.locationInWindow];
        if (v && !self.isKeyWindow) [self makeKeyWindow];
        if (v) return type == NSEventTypeLeftMouseDown ? [v mouseDown:e] : [v rightMouseDown:e];
    } else if (NSView * const v = _pressed) {
        if (type == NSEventTypeLeftMouseDragged) return [v mouseDragged:e];
        if (type == NSEventTypeLeftMouseUp) return _pressed = nil, [v mouseUp:e];
    }
    [super sendEvent:e];
}
@end
@interface CexPanel : NSPanel
@property BOOL takesKeys;
@end
@implementation CexPanel
- (BOOL)canBecomeKeyWindow {
    return self.takesKeys;
}
@end

// Holds the panes of glass above the view. The view gets the clicks.
@interface CexGlass : NSView
@end
@implementation CexGlass
- (BOOL)isFlipped {
    return YES;
}
- (NSView *)hitTest:(NSPoint)point {
    return nil;
}
@end
// What the view draws on one pane.
@interface CexPane : NSView {
  @public
    std::function<void(NSRect)> draw;
}
@end
@implementation CexPane
- (BOOL)isFlipped {
    return YES;
}
- (void)drawRect:(NSRect)dirty {
    if (draw) draw(dirty);
}
@end

@implementation CexView {
    NSTrackingArea * _tracking;
    NSEvent *        _down;
}
- (BOOL)isFlipped {
    return YES;
}
- (BOOL)isOpaque {
    return opaque;
}
- (BOOL)acceptsFirstResponder {
    // A click on a control does not take the keyboard from the active text field.
    return ![self.window.firstResponder isKindOfClass:NSTextView.class];
}
- (BOOL)acceptsFirstMouse:(NSEvent *)event {
    return YES;
}
- (BOOL)mouseDownCanMoveWindow {
    return NO;
}
- (void)viewWillDraw {
    if (layout) layout();
    [super viewWillDraw];
}
- (void)drawRect:(NSRect)dirty {
    if (draw) draw(dirty);
}
- (void)step:(CADisplayLink *)link {
    if (step) step();
}
- (void)updateTrackingAreas {
    [super updateTrackingAreas];
    if (_tracking) return;
    _tracking = [[NSTrackingArea alloc] initWithRect:NSZeroRect options:NSTrackingMouseMoved | NSTrackingMouseEnteredAndExited | NSTrackingActiveAlways | NSTrackingInVisibleRect owner:self userInfo:nil];
    [self addTrackingArea:_tracking];
}
- (Event)event:(NSEvent *)e kind:(Event::Kind)kind {
    const NSPoint p = [self convertPoint:e.locationInWindow fromView:nil];
    return { .kind = kind, .at = { static_cast<float>(p.x), static_cast<float>(p.y) }, .mods = cex::mods_from_flags(e.modifierFlags) };
}
- (void)mouseMoved:(NSEvent *)e {
    send([self event:e kind:Event::Kind::move]);
}
- (void)mouseEntered:(NSEvent *)e {
    send([self event:e kind:Event::Kind::move]);
}
- (void)mouseExited:(NSEvent *)e {
    send({ .kind = Event::Kind::move, .at = { -1e6f, -1e6f } });
}
- (void)mouseDragged:(NSEvent *)e {
    send([self event:e kind:Event::Kind::move]);
}
- (void)mouseDown:(NSEvent *)e {
    _down   = e;
    Event d = [self event:e kind:Event::Kind::down];
    d.clicks = static_cast<int>(e.clickCount);
    if (send(d)) return;
    const bool title_bar = [self.window isKindOfClass:CexWindow.class] && self.window.toolbar && d.at.y < 52;
    if (title_bar && e.clickCount == 2) [self.window performZoom:nil];
    else if (title_bar || draggable) [self.window performWindowDragWithEvent:e];
}
- (void)mouseUp:(NSEvent *)e {
    send([self event:e kind:Event::Kind::up]);
}
- (void)rightMouseDown:(NSEvent *)e {
    if (controlPresses && e.buttonNumber == 0) return [self mouseDown:e];  // The left button with Control.
    send([self event:e kind:Event::Kind::right_down]);
}
- (void)scrollWheel:(NSEvent *)e {
    Event        s = [self event:e kind:Event::Kind::scroll];
    const double k = e.hasPreciseScrollingDeltas ? 1 : 16;
    s.scroll       = { static_cast<float>(e.scrollingDeltaX * k), static_cast<float>(e.scrollingDeltaY * k) };
    if (s.scroll.x != 0 || s.scroll.y != 0) send(s);
}
- (void)magnifyWithEvent:(NSEvent *)e {
    Event s    = [self event:e kind:Event::Kind::pinch];
    s.scroll.y = static_cast<float>(e.magnification);
    send(s);
}
- (Event)key:(NSEvent *)e {
    // A shortcut means a letter. Other keyboard layouts have it on another key.
    const cex::Mods mods = cex::mods_from_flags(e.modifierFlags);
    return { .kind = Event::Kind::key, .mods = mods, .key = cex::KeyLayout::current().letter(e.keyCode, mods), .repeat = static_cast<bool>(e.isARepeat), .text = cex::str(e.characters) };
}
- (void)keyDown:(NSEvent *)e {
    if (!send([self key:e])) [super keyDown:e];
}
- (void)flagsChanged:(NSEvent *)e {
    send({ .kind = Event::Kind::modifiers, .mods = cex::mods_from_flags(e.modifierFlags) });
}
- (BOOL)performKeyEquivalent:(NSEvent *)e {
    if (!(e.modifierFlags & NSEventModifierFlagCommand)) return [super performKeyEquivalent:e];
    // The app has no Edit menu, so the text commands come from here.
    if ([self.window.firstResponder isKindOfClass:NSTextView.class]) {
        const bool shift    = e.modifierFlags & NSEventModifierFlagShift;
        const bool selected = static_cast<NSTextView *>(self.window.firstResponder).selectedRange.length > 0;
        const SEL  s        = [&]() -> SEL {
            NSString * const c = e.charactersIgnoringModifiers.lowercaseString;
            if ([c isEqualToString:@"c"]) return selected ? @selector(copy:) : nullptr;  // Without a selection, the view can copy something else.
            if ([c isEqualToString:@"v"]) return @selector(pasteAsPlainText:);
            if ([c isEqualToString:@"x"]) return @selector(cut:);
            if ([c isEqualToString:@"a"]) return @selector(selectAll:);
            return nullptr;
        }();
        if (s) return [NSApp sendAction:s to:self.window.firstResponder from:self];
        if ([e.charactersIgnoringModifiers.lowercaseString isEqualToString:@"z"]) return shift ? [self.window.undoManager redo] : [self.window.undoManager undo], YES;
    }
    return send([self key:e]) || [super performKeyEquivalent:e];
}

// The text editor of the active field.
- (void)textDidChange:(NSNotification *)n {
    send({ .kind = Event::Kind::edit });
}
- (BOOL)textView:(NSTextView *)view doCommandBySelector:(SEL)command {
    static const std::pair<SEL, cex::KeyCode> keys[] = {
        { @selector(insertNewline:), cex::key::enter }, { @selector(cancelOperation:), cex::key::escape }, { @selector(insertTab:), cex::key::tab },
        { @selector(insertBacktab:), cex::key::tab },   { @selector(moveUp:), cex::key::up },              { @selector(moveDown:), cex::key::down },
        { @selector(insertNewlineIgnoringFieldEditor:), cex::key::enter },
        { @selector(scrollPageUp:), cex::key::page_up },   { @selector(scrollPageDown:), cex::key::page_down },
        { @selector(scrollToBeginningOfDocument:), cex::key::home }, { @selector(scrollToEndOfDocument:), cex::key::end },
    };
    for (const auto & [selector, code] : keys)
        if (selector == command) return send({ .kind = Event::Kind::key, .mods = cex::mods_from_flags(NSApp.currentEvent.modifierFlags), .key = code }) || (command == @selector(insertNewline:) && !view.isVerticallyResizable);
    return NO;
}

- (NSDragOperation)draggingEntered:(id<NSDraggingInfo>)info {
    return [self draggingUpdated:info];
}
- (NSDragOperation)draggingUpdated:(id<NSDraggingInfo>)info {
    const NSPoint p = [self convertPoint:info.draggingLocation fromView:nil];
    send({ .kind = Event::Kind::move, .at = { static_cast<float>(p.x), static_cast<float>(p.y) }, .files = { "drag" } });
    return NSDragOperationCopy;
}
- (void)draggingExited:(id<NSDraggingInfo>)info {
    send({ .kind = Event::Kind::move, .at = { -1e6f, -1e6f } });
}
- (BOOL)performDragOperation:(id<NSDraggingInfo>)info {
    const NSPoint p = [self convertPoint:info.draggingLocation fromView:nil];
    Event         d{ .kind = Event::Kind::drop, .at = { static_cast<float>(p.x), static_cast<float>(p.y) } };
    for (NSURL * url in [info.draggingPasteboard readObjectsForClasses:@[ NSURL.class ] options:@{ NSPasteboardURLReadingFileURLsOnlyKey : @YES }]) d.files.push_back(cex::str(url.path));
    return !d.files.empty() && send(d);
}
- (NSDragOperation)draggingSession:(NSDraggingSession *)session sourceOperationMaskForDraggingContext:(NSDraggingContext)context {
    return NSDragOperationCopy;
}
- (void)draggingSession:(NSDraggingSession *)session endedAtPoint:(NSPoint)point operation:(NSDragOperation)operation {
    send({ .kind = Event::Kind::up, .at = { -1e6f, -1e6f } });
}
- (void)drag:(NSArray<NSDraggingItem *> *)items {
    if (_down) [self beginDraggingSessionWithItems:items event:_down source:self];
}

- (BOOL)isAccessibilityElement {
    return NO;
}
- (NSAccessibilityRole)accessibilityRole {
    return NSAccessibilityGroupRole;
}
- (NSArray *)accessibilityChildren {
    NSArray * const own = elements ? elements() : @[];
    return [own arrayByAddingObjectsFromArray:self.subviews];
}
- (id)accessibilityHitTest:(NSPoint)point {
    for (NSAccessibilityElement * e in elements ? elements() : @[])
        if (NSPointInRect(point, e.accessibilityFrame)) return e;
    return self;
}
@end

@interface CexWindowDelegate : NSObject <NSWindowDelegate>
@property(copy) dispatch_block_t closed, keyChanged, changed;
@end
@implementation CexWindowDelegate
- (void)windowWillClose:(NSNotification *)n {
    if (self.closed) self.closed();
}
- (void)windowDidBecomeKey:(NSNotification *)n {
    if (self.keyChanged) self.keyChanged();
}
- (void)windowDidResignKey:(NSNotification *)n {
    if (self.keyChanged) self.keyChanged();
}
- (void)windowDidChangeBackingProperties:(NSNotification *)n {
    if (self.changed) self.changed();
}
- (void)windowDidChangeOcclusionState:(NSNotification *)n {
    if (self.changed) self.changed();
}
@end

namespace cex::ui {
namespace {

// What VoiceOver knows about a view. `press` presses a control.
NSArray * ax_elements(NSView * view, const Ui & ui, BOOL (^press)(Id)) {
    static NSDictionary * const roles = @{ @"button" : NSAccessibilityButtonRole, @"switch" : NSAccessibilityCheckBoxRole, @"tab" : NSAccessibilityRadioButtonRole, @"row" : NSAccessibilityRowRole,
                                           @"text" : NSAccessibilityStaticTextRole, @"field" : NSAccessibilityTextFieldRole, @"link" : NSAccessibilityLinkRole, @"slider" : NSAccessibilitySliderRole, @"image" : NSAccessibilityImageRole };
    NSMutableArray * const out = [NSMutableArray new];
    for (const AxNode & n : ui.nodes()) {
        CexAxElement * const e = [CexAxElement new];
        e.accessibilityParent  = view;
        e.accessibilityRole    = roles[ns(n.role)] ?: NSAccessibilityButtonRole;
        e.accessibilityLabel   = ns(n.label);
        e.accessibilityEnabled = n.enabled;
        if (n.role == "switch" || n.role == "tab") e.accessibilityValue = @(n.value == "1");
        else if (!n.value.empty()) e.accessibilityValue = ns(n.value);
        e.accessibilityFrame = [view.window convertRectToScreen:[view convertRect:to_view(n.rect) toView:nil]];
        e.press              = [press, id = n.id] { return press(id); };
        [out addObject:e];
    }
    return out;
}

// A row of a menu that a view draws, in the colors of the menu.
struct MenuRow final : Host {
    MenuRow(RowView v, NSView * c) : view(std::move(v)), content(c) {}

    [[nodiscard]] Ui::Frame frame() const { return { rect(content.bounds).size(), theme }; }
    [[nodiscard]] float     scale() const { return content.window ? static_cast<float>(content.window.backingScaleFactor) : 2; }
    BOOL handle(Event e) {
        using enum Event::Kind;
        if (e.kind == up && !pressed) handle({ .kind = down, .at = e.at });  // The user pressed the button on the menu bar.
        if (e.kind == down || e.kind == up) pressed = e.kind == down;
        std::function<void()> action;
        Canvas                measure(nullptr, {}, scale());
        ui.run(Ui::Pass::event, [&](Ui & u) { action = view(u); }, frame(), measure, std::move(e));
        content.needsDisplay = YES;
        if (!action) return NO;
        [content.enclosingMenuItem.menu cancelTracking];
        CFRunLoopPerformBlock(CFRunLoopGetMain(), kCFRunLoopDefaultMode, ^{ action(); });  // The menu runs the loop in another mode.
        return YES;
    }
    void draw(NSRect dirty) {
        const auto of = [](NSColor * c) {
            NSColor * const s = [c colorUsingColorSpace:NSColorSpace.sRGBColorSpace];
            return Color{ static_cast<float>(s.redComponent), static_cast<float>(s.greenComponent), static_cast<float>(s.blueComponent), static_cast<float>(s.alphaComponent) };
        };
        theme.text   = of(NSColor.labelColor);
        theme.text2  = of(NSColor.secondaryLabelColor);
        theme.text3  = of(NSColor.quaternaryLabelColor);
        theme.accent = of(NSColor.selectedContentBackgroundColor);
        Canvas canvas(NSGraphicsContext.currentContext.CGContext, rect(dirty), scale(), true);
        ui.run(Ui::Pass::draw, [&](Ui & u) { view(u); }, frame(), canvas);
    }
    void set_tooltip(const std::string & text) override { content.toolTip = text.empty() ? nil : ns(text); }

    RowView         view;
    __weak NSView * content;
    Theme           theme;
    Ui              ui{ this };
    bool            pressed = false;
};
NSView * make_row(MenuItem & item) {
    CexView * const v   = [[CexView alloc] initWithFrame:NSMakeRect(0, 0, item.size.w, item.size.h)];
    const auto      row = std::make_shared<MenuRow>(std::move(item.view), v);
    v.autoresizingMask  = NSViewWidthSizable;
    v->send             = [row](Event e) { return row->handle(std::move(e)); };
    v->draw             = [row](NSRect dirty) { row->draw(dirty); };
    v->elements         = [row] { return ax_elements(row->content, row->ui, ^(Id id) { return row->handle({ .kind = Event::Kind::activate, .target = id }); }); };
    return v;
}

}  // namespace

NSMenu * make_menu(std::vector<MenuItem> items) {
    NSMenu * const menu = [NSMenu new];
    menu.autoenablesItems = NO;
    for (MenuItem & i : items) {
        if (i.separator) {
            [menu addItem:NSMenuItem.separatorItem];
            continue;
        }
        if (i.header) {
            [menu addItem:[NSMenuItem sectionHeaderWithTitle:ns(i.title)]];
            continue;
        }
        NSMenuItem * const item = [[NSMenuItem alloc] initWithTitle:ns(i.title) action:nil keyEquivalent:ns(i.key)];
        NSEventModifierFlags flags = 0;
        if (i.mods & mod::cmd) flags |= NSEventModifierFlagCommand;
        if (i.mods & mod::opt) flags |= NSEventModifierFlagOption;
        if (i.mods & mod::ctrl) flags |= NSEventModifierFlagControl;
        if (i.mods & mod::shift) flags |= NSEventModifierFlagShift;
        item.keyEquivalentModifierMask = flags;
        item.enabled = i.enabled;
        item.state   = i.checked ? NSControlStateValueOn : NSControlStateValueOff;
        if (!i.symbol.empty()) item.image = [NSImage imageWithSystemSymbolName:ns(i.symbol) accessibilityDescription:nil];
        if (i.red) item.image = [item.image imageWithSymbolConfiguration:[NSImageSymbolConfiguration configurationWithHierarchicalColor:NSColor.systemRedColor]];
        if (!i.detail.empty()) item.subtitle = ns(i.detail);
        if (i.view) item.view = make_row(i);
        if (!i.children.empty()) {
            item.submenu = make_menu(std::move(i.children));
        } else if (i.action) {
            CexMenuTarget * const target = [CexMenuTarget new];
            target.action = [action = std::move(i.action)] { action(); };
            item.target            = target;
            item.representedObject = target;  // The item keeps the target alive.
            item.action            = @selector(run:);
        } else {
            item.enabled = NO;
        }
        [menu addItem:item];
    }
    return menu;
}

struct Window::Impl final : Host {
    Impl(Window & w, WindowOptions o, View v) : owner(w), options(std::move(o)), view(std::move(v)), ui(this) {
        const bool   standard = options.kind == WindowOptions::Kind::standard;
        const NSRect frame    = options.frame ? to_native(*options.frame) : NSMakeRect(0, 0, options.size.w, options.size.h);
        if (standard) {
            NSWindowStyleMask style = options.frameless ? NSWindowStyleMaskBorderless : NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskMiniaturizable | NSWindowStyleMaskFullSizeContentView;
            if (options.resizable) style |= NSWindowStyleMaskResizable;
            CexWindow * const w1 = [[CexWindow alloc] initWithContentRect:frame styleMask:style backing:NSBackingStoreBuffered defer:YES];
            w1.takesKeys                  = YES;
            if (!options.frameless) {
                w1.titlebarAppearsTransparent = YES;
                w1.titleVisibility            = NSWindowTitleHidden;
                w1.toolbar                    = [[NSToolbar alloc] initWithIdentifier:@"cex"];  // Moves the window buttons down.
                w1.toolbarStyle               = NSWindowToolbarStyleUnified;
                w1.titlebarSeparatorStyle     = NSTitlebarSeparatorStyleNone;
            }
            window = w1;
        } else {
            CexPanel * const p = [[CexPanel alloc] initWithContentRect:frame styleMask:NSWindowStyleMaskBorderless | NSWindowStyleMaskNonactivatingPanel backing:NSBackingStoreBuffered defer:YES];
            p.takesKeys              = options.takes_keys;
            p.becomesKeyOnlyIfNeeded = YES;
            p.hidesOnDeactivate      = NO;
            p.floatingPanel          = YES;
            p.level                  = options.kind == WindowOptions::Kind::overlay ? NSScreenSaverWindowLevel : NSStatusWindowLevel + options.above;
            p.collectionBehavior     = (options.all_spaces ? NSWindowCollectionBehaviorCanJoinAllSpaces : NSWindowCollectionBehaviorMoveToActiveSpace) | NSWindowCollectionBehaviorFullScreenAuxiliary | NSWindowCollectionBehaviorIgnoresCycle;
            p.animationBehavior      = NSWindowAnimationBehaviorNone;
            window = p;
        }
        window.releasedWhenClosed = NO;
        window.title              = ns(options.title);
        window.hasShadow          = options.shadow;
        window.ignoresMouseEvents = options.ignores_mouse;
        window.colorSpace         = NSColorSpace.sRGBColorSpace;
        if (options.hidden_in_captures) window.sharingType = NSWindowSharingNone;
        if (options.min_size.w > 0) window.contentMinSize = NSMakeSize(options.min_size.w, options.min_size.h);
        if (options.clear) {
            window.opaque          = NO;
            window.backgroundColor = NSColor.clearColor;
        }

        content            = [[CexView alloc] initWithFrame:NSMakeRect(0, 0, frame.size.width, frame.size.height)];
        content->opaque    = !options.clear;
        content->draggable = options.draggable;
        content->controlPresses = options.kind == WindowOptions::Kind::overlay;
        content->layout    = [this] { layout(); };
        content->send      = [this](Event e) -> BOOL { return handle(std::move(e)); };
        content->draw      = [this](NSRect dirty) { draw(dirty); };
        content->step      = [this] { step(); };
        content->elements  = [this] { return elements(); };
        content.wantsLayer = YES;
        content.layer.contentsFormat = kCAContentsFormatRGBA8Uint;  // The default can use 8 bytes for each pixel.
        window.contentView = content;
        [content registerForDraggedTypes:@[ NSPasteboardTypeFileURL ]];

        delegate            = [CexWindowDelegate new];
        delegate.closed     = [this] { owner.closed(); };
        delegate.keyChanged = [this] { redraw(), owner.key_changed(); };
        delegate.changed    = [this] { redraw(); };
        window.delegate     = delegate;
        if (!options.frame) [window center];
        if (!options.autosave.empty()) [window setFrameAutosaveName:ns(options.autosave)];
    }
    ~Impl() override {
        [link invalidate];
        if (cursor != Cursor::arrow) [NSCursor.arrowCursor set];
        window.delegate = nil;
        content->send   = [](Event) -> BOOL { return NO; };
        content->draw   = nullptr;
        content->layout = nullptr;
        for (const Pane & p : panes) p.inside->draw = nullptr;
        content->step   = nullptr;
        content->elements = nullptr;
        [window close];
        window.contentView = nil;
    }

    [[nodiscard]] Ui::Frame frame() const {
        const NSSize s = content.bounds.size;
        return { { static_cast<float>(s.width), static_cast<float>(s.height) }, theme, CACurrentMediaTime(), static_cast<bool>(window.isKeyWindow) };
    }
    [[nodiscard]] float scale() const { return static_cast<float>(window.backingScaleFactor); }
    BOOL handle(Event e) {
        const auto keep   = alive.weak();
        const bool move   = e.kind == Event::Kind::move;
        const Id   before = ui.hovered();
        const Rect left   = ui.hovered_area();
        Canvas     measure(nullptr, {}, scale());
        ui.run(Ui::Pass::event, view, frame(), measure, std::move(e));
        if (keep.expired()) return YES;  // The action closed the window.
        const bool took = ui.took_event();
        if (ui.wants_redraw() || !(move || ui.event_area_is_all())) {
            redraw();
        } else {
            // The pointer moved from one control to another.
            if (ui.hovered() != before)
                for (const Rect & r : { left, ui.hovered_area() }) redraw(r.inset(-6));
            if (!ui.event_area().empty()) redraw(ui.event_area());
        }
        return took;
    }
    void layout() {
        for (Pane & p : panes) p.shown = false;
        Canvas measure(nullptr, {}, scale());
        ui.run(Ui::Pass::layout, view, frame(), measure);
        for (const Pane & p : panes) p.outside.hidden = !p.shown;
        [glass layoutSubtreeIfNeeded];  // The material gives its content the new size here, and not one frame later.
        laid_out = true;
    }
    void draw(NSRect dirty) {
        if (!std::exchange(laid_out, false)) layout(), laid_out = false;
        CGContextRef context = NSGraphicsContext.currentContext.CGContext;
        if (options.clear) CGContextClearRect(context, dirty);
        draw_into(context, rect(dirty), 0);
        const auto next = ui.next_frame();
        area            = ui.next_area();
        const bool seen = window.occlusionState & NSWindowOcclusionStateVisible, now = next && *next <= 40ms && seen;
        if (now && !link) {
            link = [content displayLinkWithTarget:content selector:@selector(step:)];
            [link addToRunLoop:NSRunLoop.mainRunLoop forMode:NSRunLoopCommonModes];
        }
        // A slow animation asks for 30 or 60 frames in a second, also on a display with 120.
        if (now && std::exchange(link_pause, *next) != *next) {
            const float rate = 1000.f / std::max(static_cast<float>(next->count()), 1.f);
            link.preferredFrameRateRange = *next <= 8ms ? CAFrameRateRangeDefault : CAFrameRateRangeMake(0.8f * rate, 1.2f * rate, rate);
        }
        link.paused = !now;
        later       = next && !now && seen ? Timer::once(*next, [this] { step(); }) : Timer();
    }
    void draw_into(CGContextRef context, Rect dirty, Id pane) {
        Canvas canvas(context, dirty, scale(), true);
        CGContextSetAllowsFontSmoothing(context, false);
        ui.run(Ui::Pass::draw, view, frame(), canvas, {}, pane);
        // A new field takes the keyboard after this frame, not during it.
        if (ui.wants_event())
            on_main([this, keep = alive.weak()] {
                if (!keep.expired()) handle({});
            });
    }
    void step() { area.empty() ? redraw() : redraw(area); }
    void redraw(Rect r) {
        [content setNeedsDisplayInRect:to_view(r)];
        for (const Pane & p : panes)
            if (p.rect.touches(r)) p.inside.needsDisplay = YES;
    }
    NSArray * elements() {
        return ax_elements(content, ui, [this, keep = alive.weak()](Id id) { return keep.expired() ? NO : handle({ .kind = Event::Kind::activate, .target = id }); });
    }

    // --- Host ---
    void begin_edit(Id, const std::string & text, const FieldOptions & o, const Theme & t) override {
        end_edit();
        NSScrollView * const scroll = [[NSScrollView alloc] initWithFrame:NSMakeRect(0, 0, 100, 20)];
        scroll.drawsBackground      = NO;
        scroll.borderType           = NSNoBorder;
        scroll.verticalScrollElasticity = scroll.horizontalScrollElasticity = NSScrollElasticityNone;
        scroll.automaticallyAdjustsContentInsets = NO;  // Or the text of a field in the title bar moves below the title bar.
        NSTextView * const edit = [[NSTextView alloc] initWithFrame:scroll.bounds];
        edit.richText = edit.importsGraphics = edit.usesFontPanel = NO;
        edit.automaticQuoteSubstitutionEnabled = edit.automaticDashSubstitutionEnabled = edit.automaticTextReplacementEnabled = edit.automaticSpellingCorrectionEnabled = NO;
        edit.allowsUndo                = YES;
        edit.drawsBackground           = NO;
        edit.textContainerInset        = NSZeroSize;
        edit.textContainer.lineFragmentPadding = 0;
        edit.font                      = native_font(o.font);
        edit.textColor                 = ns_color(o.color.value_or(t.text));
        edit.insertionPointColor       = ns_color(t.accent_ink);
        edit.selectedTextAttributes    = @{ NSBackgroundColorAttributeName : ns_color(fade(t.accent, 0.45f)) };
        edit.appearance                = [NSAppearance appearanceNamed:t.dark ? NSAppearanceNameDarkAqua : NSAppearanceNameAqua];
        edit.horizontallyResizable     = !o.multiline;
        edit.verticallyResizable       = o.multiline;
        edit.maxSize                   = NSMakeSize(1e6, 1e6);
        edit.textContainer.widthTracksTextView = o.multiline;
        if (!o.multiline) edit.textContainer.size = NSMakeSize(1e6, 1e6), edit.textContainer.maximumNumberOfLines = 1;
        edit.string            = ns(text);
        edit.delegate          = content;
        scroll.documentView    = edit;
        [content addSubview:scroll];
        editor      = edit;
        single_line = !o.multiline;
        if (options.kind != WindowOptions::Kind::standard) [window makeKeyWindow];
        [window makeFirstResponder:edit];
        o.select ? [edit selectAll:nil] : [edit setSelectedRange:NSMakeRange(edit.string.length, 0)];
    }
    void place_edit(Rect r, Rect clip) override {
        if (!editor) return;
        NSScrollView * const scroll = editor.enclosingScrollView;
        if (single_line) {
            const float h = std::ceil(static_cast<float>([editor.layoutManager defaultLineHeightForFont:editor.font]));
            r             = r.at_left({ r.w, h });
        }
        const NSRect frame = NSMakeRect(r.x, r.y, r.w, r.h);
        if (!NSEqualRects(scroll.frame, frame)) {
            scroll.frame = frame;
            if (!single_line) editor.frame = NSMakeRect(0, 0, r.w, std::max<CGFloat>(editor.frame.size.height, r.h));
            else editor.minSize = NSMakeSize(r.w, r.h), [editor setFrameSize:NSMakeSize(std::max<CGFloat>(editor.frame.size.width, r.w), r.h)];
        }
        // Only the window can cut the field at its edges. The tolerance is for fractions.
        const Rect seen = r.intersect(rect(content.bounds));
        scroll.hidden   = seen.empty() || !clip.inset(-0.5f).contains(seen);
    }
    void set_edit_text(const std::string & text) override {
        if (editor) editor.string = ns(text);
    }
    [[nodiscard]] std::string edit_text() const override { return editor ? str(editor.string) : std::string(); }
    void end_edit() override {
        if (!editor) return;
        NSTextView * const old = std::exchange(editor, nil);
        old.delegate = nil;
        [window makeFirstResponder:content];
        [old.enclosingScrollView removeFromSuperview];
        redraw();
    }
    void show_menu(std::vector<MenuItem> items, Point at) override {
        NSMenu * const menu = make_menu(std::move(items));
        menu.appearance     = [NSAppearance appearanceNamed:theme.dark ? NSAppearanceNameDarkAqua : NSAppearanceNameAqua];
        // The menu runs its own event loop, so it starts after this pass.
        on_main([this, keep = alive.weak(), menu, at] {
            if (keep.expired()) return;
            [menu popUpMenuPositioningItem:nil atLocation:NSMakePoint(at.x, at.y) inView:content];
            if (!keep.expired()) handle({ .kind = Event::Kind::up, .at = { -1e6f, -1e6f } });
        });
    }
    void drag_files(std::vector<std::string> paths, Rect from, Image image) override {
        NSMutableArray<NSDraggingItem *> * const items = [NSMutableArray new];
        for (const auto & path : paths) {
            NSDraggingItem * const item = [[NSDraggingItem alloc] initWithPasteboardWriter:ns_url(path)];
            NSImage * const picture = image ? [[NSImage alloc] initWithCGImage:image.cg() size:NSMakeSize(from.w, from.h)] : [NSWorkspace.sharedWorkspace iconForFile:ns(path)];
            [item setDraggingFrame:NSMakeRect(from.x, from.y, from.w, from.h) contents:picture];
            [items addObject:item];
        }
        [content drag:items];
    }
    void set_cursor(Cursor c) override {
        if (c != cursor || c != Cursor::arrow) [ns_cursor(cursor = c) set];
    }
    void set_tooltip(const std::string & text) override {
        if (text != tooltip) content.toolTip = (tooltip = text).empty() ? nil : ns(text);
    }
    void redraw() override {
        content.needsDisplay = YES;
        for (const Pane & p : panes) p.inside.needsDisplay = YES;
    }
    void haptic() override {
        [NSHapticFeedbackManager.defaultPerformer performFeedbackPattern:NSHapticFeedbackPatternAlignment performanceTime:NSHapticFeedbackPerformanceTimeDefault];
    }
    bool place_glass(Id id, Rect r, const Glass & g) override {
        if (!glass) {
            glass                  = [[CexGlass alloc] initWithFrame:content.bounds];
            glass.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
            [content addSubview:glass positioned:NSWindowBelow relativeTo:nil];  // Below a text editor.
        }
        auto p = std::ranges::find(panes, id, &Pane::id);
        if (p != panes.end() && p->dark != g.dark) [p->outside removeFromSuperview], panes.erase(p), p = panes.end();
        if (p == panes.end()) {
            CexPane * const inside = [CexPane new];
            inside->draw           = [this, id](NSRect dirty) {
                const auto pane = std::ranges::find(panes, id, &Pane::id);
                if (pane == panes.end()) return;
                CGContextRef context = NSGraphicsContext.currentContext.CGContext;
                CGContextTranslateCTM(context, -pane->rect.x, -pane->rect.y);
                draw_into(context, rect(dirty).moved(pane->rect.x, pane->rect.y), id);
            };
            p = panes.insert(panes.end(), { .id = id, .inside = inside, .outside = make_glass(g, inside), .dark = g.dark });
            p->outside.hidden = YES;
            [glass addSubview:p->outside];
        }
        if (p->rect != r) p->outside.frame = to_view(p->rect = r), p->inside.needsDisplay = YES;
        if (std::exchange(p->radius, g.radius) != g.radius) set_corners(p->outside, p->inside, g.radius);
        if (p->outside.hidden && g.enter < 1 && !reduce_motion()) grow(p->outside, g.enter);
        return p->shown = true;
    }

    Window &            owner;
    WindowOptions       options;
    View                view;
    Ui                  ui;
    Theme               theme = make_theme(true);
    NSWindow *          window;
    CexView *           content;
    CexWindowDelegate * delegate;
    CADisplayLink *     link = nil;
    std::chrono::milliseconds link_pause{};  // Between two frames.
    Rect                area;  // What the next frame of an animation changes.
    Timer               later;
    NSTextView *        editor = nil;
    bool                single_line = true;
    Cursor              cursor = Cursor::arrow;
    std::string         tooltip;
    struct Pane {
        Id        id      = 0;
        CexPane * inside  = nil;
        NSView *  outside = nil;
        Rect      rect;
        float     radius  = -1;
        bool      dark    = true, shown = false;
    };
    CexGlass *          glass = nil;
    std::vector<Pane>   panes;
    bool                laid_out = false;
    Alive               alive;
};

Window::Window(WindowOptions options, View view) : impl_(std::make_unique<Impl>(*this, std::move(options), std::move(view))) {}
Window::~Window() = default;
void Window::show(bool activate) {
    const WindowOptions & o = impl_->options;
    if (o.kind == WindowOptions::Kind::standard) {
        if (activate) [NSApp activate];
        return [impl_->window makeKeyAndOrderFront:nil];
    }
    activate && o.takes_keys ? [impl_->window makeKeyAndOrderFront:nil] : [impl_->window orderFrontRegardless];
    if (o.kind != WindowOptions::Kind::overlay || o.ignores_mouse) return;
    // An overlay opens under the pointer, and macOS sends no event for that.
    const NSPoint p = [impl_->content convertPoint:impl_->window.mouseLocationOutsideOfEventStream fromView:nil];
    impl_->handle({ .kind = Event::Kind::move, .at = { static_cast<float>(p.x), static_cast<float>(p.y) }, .mods = cex::mods_from_flags(NSEvent.modifierFlags) });
}
void       Window::hide() { [impl_->window orderOut:nil]; }
bool       Window::visible() const { return impl_->window.isVisible; }
bool       Window::key() const { return impl_->window.isKeyWindow; }
void       Window::redraw() { impl_->redraw(); }
void       Window::redraw(Rect r) { impl_->redraw(r); }
Rect       Window::frame() const { return from_native(impl_->window.frame); }
Ui &       Window::ui() { return impl_->ui; }
NSWindow * Window::native() const { return impl_->window; }
NSView *   Window::content() const { return impl_->content; }
void       Window::set_title(const std::string & title) { impl_->window.title = ns(title); }
void       Window::set_ignores_mouse(bool on) { impl_->window.ignoresMouseEvents = on; }
void       Window::take_keys(bool on) {
    CexPanel * const p = static_cast<CexPanel *>(impl_->window);
    p.takesKeys        = on;
    if (on) return [p makeKeyWindow];
    if (!p.isKeyWindow) return;
    // The other app gets the keyboard back when a key window closes. This one must stay, so an empty one takes the keys and closes.
    CexPanel * const empty = [[CexPanel alloc] initWithContentRect:NSMakeRect(0, 0, 1, 1) styleMask:p.styleMask backing:NSBackingStoreBuffered defer:YES];
    empty.takesKeys = YES, empty.releasedWhenClosed = NO, empty.alphaValue = 0;
    [empty makeKeyAndOrderFront:nil];
    [empty close];
}
void       Window::set_theme(const Theme & t) {
    impl_->theme = t;
    impl_->window.appearance = [NSAppearance appearanceNamed:t.dark ? NSAppearanceNameDarkAqua : NSAppearanceNameAqua];
    if (!impl_->options.clear) impl_->window.backgroundColor = ns_color(t.window);
    redraw();
}
void Window::set_frame(Rect r, std::chrono::milliseconds animation) {
    if (animation <= 0ms) return [impl_->window setFrame:to_native(r) display:YES];
    [NSAnimationContext runAnimationGroup:^(NSAnimationContext * context) {
        context.duration       = std::chrono::duration<double>(animation).count();
        context.timingFunction = [CAMediaTimingFunction functionWithControlPoints:0.23:1:0.32:1];
        [impl_->window.animator setFrame:to_native(r) display:YES];
    }];
}
void Window::set_alpha(float a, std::chrono::milliseconds animation) {
    if (animation <= 0ms) return void(impl_->window.alphaValue = a);
    [NSAnimationContext runAnimationGroup:^(NSAnimationContext * context) {
        context.duration = std::chrono::duration<double>(animation).count();
        impl_->window.animator.alphaValue = a;
    }];
}

std::vector<Screen> screens() {
    std::vector<Screen> out;
    for (NSScreen * s in NSScreen.screens) {
        Screen v{ .frame = from_native(s.frame), .visible = from_native(s.visibleFrame), .scale = static_cast<float>(s.backingScaleFactor), .id = [s.deviceDescription[@"NSScreenNumber"] unsignedIntValue] };
        if (s.safeAreaInsets.top > 0) v.notch = static_cast<float>(s.frame.size.width - s.auxiliaryTopLeftArea.size.width - s.auxiliaryTopRightArea.size.width), v.notch_height = static_cast<float>(s.safeAreaInsets.top);
        out.push_back(v);
    }
    return out;
}
Screen screen_at(Point p) {
    const auto all = screens();
    for (const Screen & s : all)
        if (s.frame.contains(p)) return s;
    return all.empty() ? Screen{ .frame = { 0, 0, 1440, 900 }, .visible = { 0, 24, 1440, 876 } } : all.front();
}
Point screen_pointer() {
    const NSPoint p = NSEvent.mouseLocation;
    return { static_cast<float>(p.x), main_height() - static_cast<float>(p.y) };
}
bool system_is_dark() {
    // Reads the preference directly, because the app can have an appearance of its own.
    return [[NSUserDefaults.standardUserDefaults stringForKey:@"AppleInterfaceStyle"] isEqualToString:@"Dark"];
}
Subscription on_system_appearance(Fn<void()> f) {
    NSDistributedNotificationCenter * const center = NSDistributedNotificationCenter.defaultCenter;
    auto                                    shared = std::make_shared<Fn<void()>>(std::move(f));
    const id token = [center addObserverForName:@"AppleInterfaceThemeChangedNotification" object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *) { (*shared)(); }];
    return Subscription(std::shared_ptr<void>(nullptr, [center, token](void *) { [center removeObserver:token]; }));
}
std::array<Subscription, 2> follow_theme(SettingsStore & settings, Fn<void(const Theme &)> f) {
    const auto tell = [&settings, shared = std::make_shared<Fn<void(const Theme &)>>(std::move(f))] { (*shared)(make_theme(*settings, system_is_dark())); };
    tell();
    return { settings.changed.connect([tell](const Settings &) { tell(); }), on_system_appearance(tell) };
}
bool reduce_motion() { return NSWorkspace.sharedWorkspace.accessibilityDisplayShouldReduceMotion; }

// --- Pictures ---------------------------------------------------------------------------------------------------

struct Stage::Bitmap {
    size_t                   w, h;
    std::vector<uint32_t>    data;
    std::shared_ptr<CGContext> context;
    Bitmap(Size s, float scale) : w(static_cast<size_t>(s.w * scale)), h(static_cast<size_t>(s.h * scale)), data(w * h) {
        const Cf<CGColorSpaceRef> space(CGColorSpaceCreateWithName(kCGColorSpaceSRGB));
        context.reset(CGBitmapContextCreate(data.data(), w, h, 8, w * 4, space.get(), static_cast<uint32_t>(kCGImageAlphaPremultipliedLast)), CGContextRelease);
        CGContextSetAllowsFontSmoothing(context.get(), false);
        CGContextTranslateCTM(context.get(), 0, static_cast<CGFloat>(h));
        CGContextScaleCTM(context.get(), scale, -scale);
    }
};

// The keyboard and the menus of a stage.
struct Stage::Input final : Host {
    void begin_edit(Id, const std::string & now, const FieldOptions &, const Theme &) override { text = now; }
    void set_edit_text(const std::string & now) override { text = now; }
    [[nodiscard]] std::string edit_text() const override { return text; }
    [[nodiscard]] bool        draws_edit() const override { return false; }
    void show_menu(std::vector<MenuItem> items, Point) override { menu = std::move(items); }
    std::string           text;
    std::vector<MenuItem> menu;
};

Stage::Stage(View view, Size size, const Theme & theme, float scale)
    : bitmap_(std::make_shared<Bitmap>(size, scale)), input_(std::make_shared<Input>()), view_(std::move(view)), size_(size), theme_(theme), scale_(scale), ui_(input_.get()) {
    draw();
}
void Stage::draw(Rect dirty) {
    if (dirty.empty()) dirty = { 0, 0, size_.w, size_.h };
    Canvas     measure(nullptr, {}, scale_), canvas(bitmap_->context.get(), dirty, scale_);
    const auto clip = canvas.clip(dirty);
    CGContextClearRect(canvas.cg(), to_view(dirty));
    ui_.run(Ui::Pass::layout, view_, { size_, theme_, time_, true }, measure);
    ui_.run(Ui::Pass::draw, view_, { size_, theme_, time_, true }, canvas);
    if (ui_.wants_event()) send({});  // As in a window, a new field takes the keyboard after the frame.
}
void Stage::send(Event e) {
    Canvas measure(nullptr, {}, scale_);
    ui_.run(Ui::Pass::event, view_, { size_, theme_, time_, true }, measure, std::move(e));
    draw(ui_.event_area_is_all() && !ui_.wants_redraw() ? ui_.event_area() : Rect{});
}
void Stage::click(Point p) {
    send({ .kind = Event::Kind::move, .at = p });
    send({ .kind = Event::Kind::down, .at = p, .clicks = 1 });
    send({ .kind = Event::Kind::up, .at = p });
}
const AxNode * Stage::find(std::string_view label) const {
    for (const AxNode & n : ui_.nodes())
        if (n.label == label) return &n;
    return nullptr;
}
bool Stage::press(std::string_view label) {
    const AxNode * n = find(label);
    if (!n) return false;
    send({ .kind = Event::Kind::activate, .target = n->id });
    return true;
}
void Stage::type(std::string_view text) {
    input_->text = text;
    send({ .kind = Event::Kind::edit });
}
std::vector<MenuItem> Stage::take_menu() { return std::exchange(input_->menu, {}); }
void                  Stage::advance(double seconds) {
    for (double t = 0; t < seconds; t += 1.0 / 60) {
        time_ += 1.0 / 60;
        draw();
        if (!ui_.next_frame()) break;
    }
}
std::vector<uint32_t> Stage::pixels() { return bitmap_->data; }
Result<>              Stage::save_png(const std::string & path) {
    const Cf<CGImageRef>            image(CGBitmapContextCreateImage(bitmap_->context.get()));
    const Cf<CGImageDestinationRef> file(CGImageDestinationCreateWithURL((__bridge CFURLRef)ns_url(path), (__bridge CFStringRef)UTTypePNG.identifier, 1, nullptr));
    if (!file) return fail("cannot write {}", path);
    CGImageDestinationAddImage(file.get(), image.get(), nullptr);
    return CGImageDestinationFinalize(file.get()) ? Result<>{} : fail("cannot write {}", path);
}

}  // namespace cex::ui
