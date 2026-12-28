#include "../base/async.hpp"
#include "../base/text.hpp"
#include "ax.h"
#include "catalog.hpp"
#include "huddle.hpp"

namespace cex {
namespace {

constexpr auto   kLook = 100ms, kIdle = 500ms, kNoSlack = 1000ms, kSame = 375ms, kFullLook = 1000ms;
constexpr size_t kMaxTiles = 32, kMaxNames = 4;

NSString * const kTile = @"p-huddle_peer_tile", * const kNameLabel = @"p-huddle_peer_tile__name_overlay", * const kSpeaking = @"p-huddle_peer_tile__overlay--active_speaker";

bool        has_class(NSArray * values, NSString * name) { return [ax::as<NSArray>(values[4]) containsObject:name]; }
std::string text(id value) { return one_line(str(ax::as<NSString>(value)), 200); }
bool        same(const CallLook & a, const CallLook & b) {
    const auto all = [](const CallLook::Person & p) { return std::tie(p.id, p.name, p.self); };
    return a.certain == b.certain && a.speaker == b.speaker && std::ranges::equal(a.people, b.people, {}, all, all);
}

// Lives on its queue. It ends when nobody has the function `seen` anymore.
struct SlackReader : std::enable_shared_from_this<SlackReader>, NoCopy {
    using Seen = Fn<void(const CallLook &)>;
    const dispatch_queue_t    queue = dispatch_queue_create("cex.slack", dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL, QOS_CLASS_UTILITY, 0));
    const std::weak_ptr<Seen> seen;
    NSArray<NSString *> *     attributes = @[ @"AXRole", @"AXTitle", @"AXDescription", @"AXDOMIdentifier", @"AXDOMClassList", @"AXChildren" ];
    NSRunningApplication *    slack      = nil;
    id                        app        = nil;
    std::vector<id>           tiles;  // From the last full look, which is slow. A tile tells if its person speaks.
    Clock::time_point         full_look;
    CallLook                  last;

    explicit SlackReader(const std::shared_ptr<Seen> & f) : seen(f) {}

    void run() {
        std::chrono::milliseconds wait;
        @autoreleasepool {
            if (seen.expired()) return;
            wait = look();
        }
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, std::chrono::nanoseconds(wait).count()), queue, [self = shared_from_this()] { self->run(); });
    }
    std::chrono::milliseconds look() {
        if (!AXIsProcessTrusted() || !find_slack()) return tell({}, Clock::now()), kNoSlack;
        const auto start = Clock::now();
        if (!tiles.empty() && start < full_look)
            if (const auto now = look_at_tiles(start)) return tell(*now, start), kLook;
        const auto took = tell(look_at_windows(start), start);
        // A full look asks for thousands of elements, so it gets at most a tenth of the time of Slack.
        full_look = Clock::now() + std::max<std::chrono::milliseconds>(kFullLook, took * 10);
        return tiles.empty() ? std::max<std::chrono::milliseconds>(kIdle, took * 10) : kLook;
    }
    bool find_slack() {
        if (slack && !slack.terminated) return true;
        tiles.clear();
        slack = [NSRunningApplication runningApplicationsWithBundleIdentifier:ns(kSlackKey)].firstObject;
        if (!slack) return false;
        app = CFBridgingRelease(AXUIElementCreateApplication(slack.processIdentifier));
        AXUIElementSetMessagingTimeout(ax::ref(app), 0.25f);
        ax::want_web_content(app);
        return true;
    }

    // Empty if a tile is gone.
    std::optional<CallLook> look_at_tiles(Clock::time_point start) {
        ax::Budget              budget{ .answer = 0.25f, .elements = 512, .end = start + 120ms };
        std::vector<HuddleTile> found;
        for (const id & tile : tiles) {
            NSArray * const values = ax::get(tile, attributes, budget);
            if (!values || !is_tile(values)) return {};
            found.push_back(read_tile(0, values, budget));
        }
        return budget.over ? std::nullopt : std::optional(read_tiles(found));
    }
    CallLook look_at_windows(Clock::time_point start) {
        tiles.clear();
        ax::Budget              budget{ .answer = 0.25f, .elements = 4000, .end = start + 400ms };
        std::vector<HuddleTile> found;
        int                     index = 0;
        for (const id & window : ax::windows(app)) {
            ++index;
            if (ax::as<NSNumber>(ax::get(window, NSAccessibilityMinimizedAttribute)).boolValue) continue;  // Slack does not update a hidden window.
            ax::walk(window, attributes, budget, [&](id element, NSArray * values) {
                if (!is_tile(values)) return true;
                tiles.push_back(element);
                found.push_back(read_tile(index, values, budget));
                return false;
            });
        }
        CallLook now = budget.over ? CallLook{ .certain = false } : read_tiles(found);
        if (now.people.empty() || tiles.size() > kMaxTiles) tiles.clear();
        return now;
    }
    static bool is_tile(NSArray * values) { return [ax::as<NSString>(values[0]) isEqualToString:@"AXCell"] && has_class(values, kTile); }
    HuddleTile read_tile(int window, NSArray * tile, ax::Budget & budget) {
        HuddleTile out{ .window = window, .speaking = has_class(tile, kSpeaking), .dom_id = text(tile[3]), .title = text(tile[1]), .description = text(tile[2]) };
        for (id child in ax::as<NSArray>(tile.lastObject))
            ax::walk(child, attributes, budget, [&](id element, NSArray * values) {
                out.speaking |= has_class(values, kSpeaking);
                if (!has_class(values, kNameLabel)) return true;
                ax::walk(element, attributes, budget, [&](id part, NSArray * label) {
                    const bool name = [ax::as<NSString>(label[0]) isEqualToString:NSAccessibilityStaticTextRole] && out.names.size() < kMaxNames;
                    if (name && budget.spend()) out.names.push_back(text(ax::get(part, NSAccessibilityValueAttribute)));
                    return true;
                });
                return false;
            });
        return out;
    }

    std::chrono::milliseconds tell(CallLook now, Clock::time_point start) {
        const auto took   = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start);
        const bool hidden = now.certain && now.people.empty();
        if (same(now, last) && (hidden || start < last.at + kSame)) return took;
        now.at = start, now.took = took;
        last = std::move(now);
        on_main([f = seen, look = last] {
            if (const auto here = f.lock()) (*here)(look);
        });
        return took;
    }
};

}  // namespace

Subscription watch_huddle(Fn<void(const CallLook &)> seen) {
    auto       function = std::make_shared<SlackReader::Seen>(std::move(seen));
    const auto reader   = std::make_shared<SlackReader>(function);
    dispatch_async(reader->queue, [reader] { reader->run(); });
    return Subscription(std::move(function));
}

}  // namespace cex
