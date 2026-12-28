#include "../base/async.hpp"
#include "../base/text.hpp"
#include "ax.h"
#include "watch.hpp"

namespace cex {
namespace {

constexpr size_t kMaxFound = 16, kMaxWindows = 6;

// What the windows of a browser show.
struct Found {
    std::vector<std::string> urls, titles;

    static void add(std::vector<std::string> & list, std::string s) {
        if (!s.empty() && list.size() < kMaxFound && !std::ranges::contains(list, s)) list.push_back(std::move(s));
    }
    void add(id url, id title) {
        if (NSURL * const u = ax::as<NSURL>(url)) url = u.absoluteString;
        std::string address = str(ax::as<NSString>(url));
        address.resize(std::min(address.size(), address.find_first_of("?#")));  // Only the page, without what the user does there.
        if (address.size() <= 512 && (starts_ascii(address, "https://") || starts_ascii(address, "http://"))) add(urls, std::move(address));
        add(titles, one_line(str(ax::as<NSString>(title)), 256));
    }
};

struct BrowserReader : NoCopy {
    std::vector<pid_t> asked;  // These browsers show their web content.
    SerialQueue        queue{ "cex.browser", Qos::utility };

    void read(pid_t pid, ax::Budget & budget, Found & found) {
        const id app = CFBridgingRelease(AXUIElementCreateApplication(pid));
        AXUIElementSetMessagingTimeout(ax::ref(app), 0.05f);
        if (!std::ranges::contains(asked, pid)) ax::want_web_content(app), asked.push_back(pid);

        // First the page with the focus. A page can contain other pages, and the outermost one is the call.
        NSArray * const up = @[ NSAccessibilityRoleAttribute, NSAccessibilityURLAttribute, NSAccessibilityTitleAttribute, NSAccessibilityParentAttribute ];
        NSArray *       page = nil;
        for (NSArray * values = ax::get(ax::get(app, NSAccessibilityFocusedUIElementAttribute), up, budget); values; values = ax::get(values.lastObject, up, budget)) {
            if ([values[0] isEqual:@"AXWebArea"]) page = values;
            if ([values[0] isEqual:NSAccessibilityWindowRole]) break;
        }
        if (page) found.add(page[1], page[2]);

        NSArray * const down    = @[ NSAccessibilityRoleAttribute, NSAccessibilityURLAttribute, NSAccessibilityTitleAttribute, NSAccessibilityChildrenAttribute ];
        auto            windows = ax::windows(app);
        windows.resize(std::min(windows.size(), kMaxWindows));
        for (const id & window : windows) {
            found.add(ax::get(window, NSAccessibilityDocumentAttribute), ax::get(window, NSAccessibilityTitleAttribute));
            budget.elements = 320;
            ax::walk(window, down, budget, [&](id, NSArray * values) {
                if (![values[0] isEqual:@"AXWebArea"]) return true;
                found.add(values[1], values[2]);
                return false;
            });
            budget.over = Clock::now() >= budget.end;
        }
    }
};

}  // namespace

Fn<void(const std::string &, Fn<void(Page)>)> browser_reader() {
    return [reader = std::make_shared<BrowserReader>()](const std::string & browser, Fn<void(Page)> done) {
        reader->queue.run([r = reader.get(), browser, done = std::move(done)]() mutable {
            Found found;
            @autoreleasepool {
                ax::Budget budget{ .elements = 64, .end = Clock::now() + 120ms };
                if (AXIsProcessTrusted())
                    for (NSRunningApplication * app in [NSRunningApplication runningApplicationsWithBundleIdentifier:ns(browser)]) r->read(app.processIdentifier, budget, found);
            }
            on_main([page = call_page(found.urls, found.titles), done = std::move(done)] { done(page); });
        });
    };
}

}  // namespace cex
