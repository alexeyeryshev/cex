#include "process.hpp"

#include "../base/apple.h"

#import <AppKit/AppKit.h>

#include <csignal>
#include <unistd.h>

@interface CexAppDelegate : NSObject <NSApplicationDelegate>
@property(copy) dispatch_block_t reopened, quitting;
@end
@implementation CexAppDelegate
- (BOOL)applicationShouldHandleReopen:(NSApplication *)app hasVisibleWindows:(BOOL)visible {
    self.reopened();
    return NO;
}
- (NSApplicationTerminateReply)applicationShouldTerminate:(NSApplication *)app {
    self.quitting();
    return NSTerminateLater;  // A logout waits also.
}
@end

namespace cex {
namespace {

struct Command {
    NSString *           title;
    SEL                  action;
    NSString *           key   = @"";
    NSEventModifierFlags flags = NSEventModifierFlagCommand;
};

// The first responder gets the commands of the Edit menu, so text fields of macOS panels work also.
NSMenu * main_menu() {
    const std::initializer_list<std::pair<NSString *, std::vector<Command>>> menus = {
        { @"Cex", { { @"Hide Cex", @selector(hide:), @"h" },
                    { @"Hide Others", @selector(hideOtherApplications:), @"h", NSEventModifierFlagCommand | NSEventModifierFlagOption },
                    { @"Show All", @selector(unhideAllApplications:) },
                    {},
                    { @"Quit Cex", @selector(terminate:), @"q" } } },
        { @"Edit", { { @"Undo", @selector(undo:), @"z" },
                     { @"Redo", @selector(redo:), @"z", NSEventModifierFlagCommand | NSEventModifierFlagShift },
                     {},
                     { @"Cut", @selector(cut:), @"x" },
                     { @"Copy", @selector(copy:), @"c" },
                     { @"Paste", @selector(paste:), @"v" },
                     { @"Select All", @selector(selectAll:), @"a" } } },
        { @"View", { { @"Enter Full Screen", @selector(toggleFullScreen:), @"f", NSEventModifierFlagCommand | NSEventModifierFlagControl } } },
        { @"Window", { { @"Minimize", @selector(performMiniaturize:), @"m" }, { @"Zoom", @selector(performZoom:) }, { @"Close", @selector(performClose:), @"w" } } },
    };
    NSMenu * const bar = [NSMenu new];
    for (const auto & [title, commands] : menus) {
        NSMenu * const menu = [[NSMenu alloc] initWithTitle:title];
        for (const Command & c : commands) {
            if (c.title) [menu addItemWithTitle:c.title action:c.action keyEquivalent:c.key].keyEquivalentModifierMask = c.flags;
            else [menu addItem:NSMenuItem.separatorItem];
        }
        [bar addItemWithTitle:title action:nil keyEquivalent:@""].submenu = menu;
    }
    return bar;
}

}  // namespace

struct Process::Impl {
    CexAppDelegate *  delegate   = [CexAppDelegate new];
    dispatch_source_t terminated = nil;
};

Process::Process() : impl_(std::make_unique<Impl>()) {
    [NSApplication sharedApplication];
    NSWindow.allowsAutomaticWindowTabbing = NO;
    impl_->delegate.reopened = [this] { reopened(); };
    impl_->delegate.quitting = [this] { quitting(); };
    NSApp.delegate           = impl_->delegate;
    NSApp.activationPolicy   = NSApplicationActivationPolicyAccessory;
}
Process::~Process() = default;

void Process::run() {
    // `kill` saves the work first, as a quit does.
    ::signal(SIGTERM, SIG_IGN);
    impl_->terminated = dispatch_source_create(DISPATCH_SOURCE_TYPE_SIGNAL, SIGTERM, 0, dispatch_get_main_queue());
    dispatch_source_set_event_handler(impl_->terminated, ^{ quit(); });
    dispatch_activate(impl_->terminated);
    [NSApp run];
    finish();
}

bool Process::dock_icon() const { return NSApp.activationPolicy == NSApplicationActivationPolicyRegular; }
void Process::set_dock_icon(bool visible) {
    if (visible == dock_icon()) return;
    if (visible && !NSApp.mainMenu) NSApp.mainMenu = main_menu();
    NSApp.activationPolicy = visible ? NSApplicationActivationPolicyRegular : NSApplicationActivationPolicyAccessory;
}

// Not `terminate:`, because it waits in a run loop of its own. The main queue does not run there if the caller is on this queue.
void Process::quit() { quitting(); }
void Process::finish() { ::_exit(0); }

Result<> Process::save_window(const std::string & path) {
    for (NSWindow * w in NSApp.orderedWindows) {
        if (!(w.styleMask & NSWindowStyleMaskTitled) || !w.visible) continue;
        NSView * const view = w.contentView;
        NSBitmapImageRep * const picture = [view bitmapImageRepForCachingDisplayInRect:view.bounds];
        [view cacheDisplayInRect:view.bounds toBitmapImageRep:picture];
        NSData * const png = [picture representationUsingType:NSBitmapImageFileTypePNG properties:@{}];
        return [png writeToFile:ns(path) atomically:YES] ? Result<>{} : fail("cannot write {}", path);
    }
    return fail("no window is open");
}

}  // namespace cex
