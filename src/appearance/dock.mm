#include "appearance.hpp"

#import <AppKit/AppKit.h>

#include "../base/paths.hpp"

namespace cex {

void show_in_dock(AppIcon icon) {
    // The app bundle has the ruby icon. The Dock never shows more than 128 points.
    const ui::Image image = icon == AppIcon::ruby ? ui::Image() : ui::Image::load(resource_path(std::format("icons/{}.png", name_of(icon))), 256);
    NSApp.applicationIconImage = image ? [[NSImage alloc] initWithCGImage:image.cg() size:NSMakeSize(128, 128)] : nil;
}

}  // namespace cex
