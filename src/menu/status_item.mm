#include "../base/apple.h"
#include "../base/paths.hpp"
#include "../ui/glyph.hpp"
#include "menu.hpp"

#import <AppKit/AppKit.h>

@interface CexStatusMenu : NSObject <NSMenuDelegate>
@property(copy) dispatch_block_t opens, closed;
@end
@implementation CexStatusMenu
- (void)menuNeedsUpdate:(NSMenu *)menu {
    self.opens();
}
- (void)menuDidClose:(NSMenu *)menu {
    self.closed();
}
@end

namespace cex {
using namespace std::chrono_literals;
using Icon = StatusLook::Icon;

namespace {

constexpr float kIcon = 18;

// The grail in black. The dot of a recording has a gap around it.
NSImage * grail(bool recording) {
    NSImage * const icon = [NSImage new];
    for (const float scale : { 1.f, 2.f }) {
        const ui::Image pixels = ui::Image::draw({ kIcon, kIcon }, scale, [&](ui::Canvas & c) {
            c.fill(ui::grail_glyph(), ui::kBlack);
            if (!recording) return;
            constexpr ui::Rect kDot{ 12, 12, 5, 5 };
            CGContextSetBlendMode(c.cg(), kCGBlendModeClear);
            c.fill(kDot.moved(-1, -1).unite(kDot.moved(1, 1)), ui::kBlack, 3.5f);
            CGContextSetBlendMode(c.cg(), kCGBlendModeNormal);
            c.fill(kDot, ui::kBlack, 2.5f);
        });
        NSBitmapImageRep * const rep = [[NSBitmapImageRep alloc] initWithCGImage:pixels.cg()];
        rep.size = NSMakeSize(kIcon, kIcon);
        [icon addRepresentation:rep];
    }
    return icon;
}
NSColor * tint(Icon icon) {
    return icon == Icon::movie || icon == Icon::error ? NSColor.systemRedColor : icon == Icon::call ? NSColor.controlAccentColor : nil;
}

}  // namespace

NSImage * status_image(const StatusLook & look) {
    struct Entry {
        const char * file, * symbol, * label;  // Without the file, the symbol.
    };
    static constexpr Entry kIcons[] = { { "icons/menubar-idle@2x.png", "waveform", "Cex" },
                                        { "icons/menubar-recording@2x.png", "record.circle.fill", "Cex is recording" },
                                        { "icons/menubar-idle@2x.png", "waveform", "Cex is recording" },
                                        { nullptr, "phone.fill", "Call detected" },
                                        { nullptr, "exclamationmark.triangle", "Cex error" } };
    const auto & [file, symbol, label] = kIcons[std::to_underlying(look.icon)];
    NSImage * image = !file ? nil : look.grail ? grail(look.icon == Icon::recording) : [[NSImage alloc] initWithContentsOfFile:ns(resource_path(file))];
    if (image) image.size = NSMakeSize(kIcon, kIcon);
    else image = [NSImage imageWithSystemSymbolName:@(symbol) accessibilityDescription:nil];
    [image setTemplate:YES];
    image.accessibilityDescription = @(label);
    return image;
}

struct StatusItem::Impl {
    Impl(SettingsStore & s, Source f, MenuActions a) : settings(s), source(std::move(f)), actions(std::move(a)), on_settings(s.changed.connect([this](const Settings &) { refresh(); })) {
        delegate              = [CexStatusMenu new];
        delegate.opens        = [this] { open(); };
        delegate.closed       = [this] { closed(); };
        menu                  = [NSMenu new];
        menu.delegate         = delegate;
        menu.autoenablesItems = NO;
        refresh();
    }
    ~Impl() {
        menu.delegate = nil;
        show(false);
    }

    void refresh() {
        const Activity   now  = source.activity();
        const StatusLook look = status_look(*settings, now);
        show(look.visible);
        if (item && look != shown) {
            NSImage * __strong & icon    = icons[look.grail][std::to_underlying(look.icon)];  // They stay, because each dictation needs two of them.
            item.button.image            = icon = icon ?: status_image(look);
            item.button.contentTintColor = tint(look.icon);
            item.button.title            = ns(look.title);
            shown                        = look;
        }
        if (is_open) show_time(now);
        // The next second of the time that the user sees.
        const auto time = now.movie ? now.movie : now.meeting;
        clock = time && (is_open || !look.title.empty()) ? Timer::once(1000ms - *time % 1000ms, [this] { refresh(); }, 50ms) : Timer();
    }
    void show(bool visible) {
        if (visible == (item != nil)) return;
        shown.reset();
        if (visible) {
            item                      = [NSStatusBar.systemStatusBar statusItemWithLength:NSVariableStatusItemLength];
            item.menu                 = menu;
            item.button.font          = [NSFont monospacedDigitSystemFontOfSize:13 weight:NSFontWeightRegular];
            item.button.imagePosition = NSImageLeading;
        } else {
            [NSStatusBar.systemStatusBar removeStatusItem:item];
            item = nil;
        }
    }

    // --- The menu ---
    void open() {
        is_open        = true;
        state          = source.menu();
        state.activity = source.activity();
        load_pictures();
        fill(ui::make_menu(menu_items(settings, state, actions)));
        refresh();
    }
    void closed() {
        is_open = false;
        // AppKit sends the action of an item after this. Then nobody needs the items.
        empty = Timer::once(1s, [this] {
            if (!is_open) state = {}, fill(nil);
        });
    }
    void fill(NSMenu * from) {
        [menu removeAllItems];
        while (from.numberOfItems) {
            NSMenuItem * const i = [from itemAtIndex:0];
            [from removeItemAtIndex:0];
            [menu addItem:i];
        }
    }
    // The times are in the first four items. If there are other items now, the user sees them the next time: an item keeps its action.
    void show_time(const Activity & now) {
        const auto kind = [](const Activity & a) { return std::tuple(a.movie.has_value(), a.meeting.has_value(), a.busy_meeting); };
        if (kind(state.activity) != kind(now)) return;
        state.activity   = now;
        const auto items = menu_items(settings, state, actions);
        if (static_cast<NSInteger>(items.size()) != menu.numberOfItems) return;
        for (NSInteger n = 0; n < 4; ++n) [menu itemAtIndex:n].title = ns(items[static_cast<size_t>(n)].title);
    }
    // A picture from the last time appears at once.
    void load_pictures() {
        const auto before = std::exchange(captures, {});
        for (auto & c : state.captures | std::views::take(3)) {
            const auto old = std::ranges::find_if(before, [&](const auto & o) { return o.path == c.path && o.modified_ms == c.modified_ms; });
            c.picture      = old != before.end() ? old->picture : std::make_shared<ui::Image>();
            captures.push_back(c);
            if (old != before.end()) continue;
            actions.picture(c, [this, keep = alive.weak(), to = c.picture](ui::Image image) {
                *to = std::move(image);
                if (keep.expired()) return;
                for (NSMenuItem * i in menu.itemArray) i.view.needsDisplay = YES;
            });
        }
    }

    SettingsStore &                 settings;
    Source                          source;
    MenuActions                     actions;
    NSStatusItem *                  item = nil;  // Nil while the icon is hidden.
    NSMenu *                        menu;
    CexStatusMenu *                 delegate;
    std::array<NSImage *, 5>        icons[2]{};
    std::optional<StatusLook>       shown;
    bool                            is_open = false;
    MenuState                       state;     // Of the open menu.
    std::vector<MenuState::Capture> captures;  // Of the last menu.
    Timer                           clock, empty;
    Subscription                    on_settings;
    Alive                           alive;
};

StatusItem::StatusItem(SettingsStore & settings, Source source, MenuActions actions) : impl_(std::make_unique<Impl>(settings, std::move(source), std::move(actions))) {}
StatusItem::~StatusItem() = default;
void     StatusItem::refresh() { impl_->refresh(); }
NSMenu * StatusItem::menu() const { return impl_->menu; }

}  // namespace cex
