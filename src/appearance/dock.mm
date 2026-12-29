#include "appearance.hpp"

#import <AppKit/AppKit.h>

#include <libproc.h>
#include <sys/stat.h>

namespace cex {

// The bundle has the grail, so macOS shows it without help. But the Dock keeps the icon of an app that it knows: if it runs since before this copy of
// the app came, it can still show the icon of the copy before.
bool dock_can_be_wrong(const std::string & program) {
    struct stat  app {};
    proc_bsdinfo dock{};
    const pid_t  pid = [NSRunningApplication runningApplicationsWithBundleIdentifier:@"com.apple.dock"].firstObject.processIdentifier;
    if (::stat(program.c_str(), &app) != 0 || ::proc_pidinfo(pid, PROC_PIDTBSDINFO, 0, &dock, sizeof dock) != sizeof dock) return true;
    return app.st_ctimespec.tv_sec >= static_cast<time_t>(dock.pbi_start_tvsec);
}

void show_in_dock(AppIcon icon, bool always) {
    // A picture needs 3 MB in the app, because AppKit makes a drawing area for it. The Dock and the app switcher never show more than 128 points.
    const ui::Image image = always || icon != AppIcon::grail ? ui::Image::load(resource_path(std::format("icons/{}.png", name_of(icon))), 256) : ui::Image();
    NSApp.applicationIconImage = image ? [[NSImage alloc] initWithCGImage:image.cg() size:NSMakeSize(128, 128)] : nil;
}

}  // namespace cex
