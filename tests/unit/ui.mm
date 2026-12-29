#include "check.hpp"
#include "ui/page.hpp"

#import <AppKit/AppKit.h>

#include "ui/window.hpp"

namespace cex {
using namespace ui;

static const Theme kDark = make_theme(true);

TEST("controls report a click one time") {
    int   buttons = 0, toggles = 0;
    int   choice = 0;
    bool  on = false;
    Stage stage([&](Ui & ui) {
        buttons += ui.button({ 10, 10, 80, 24 }, "Press");
        buttons += ui.button({ 10, 50, 80, 24 }, "Off", { .enabled = false });
        if (ui.toggle({ 10, 90, 36, 18 }, on, "Switch")) on = !on, ++toggles;
        if (const auto n = ui.segments({ 10, 130, 200, 24 }, { "One", "Two", "Three" }, choice, "Choice")) choice = *n;
    }, { 300, 200 }, kDark);
    CHECK(stage.press("Press") && stage.press("Switch") && stage.press("Choice: Three"));
    CHECK(buttons == 1 && toggles == 1 && on && choice == 2);
    stage.click({ 20, 60 });
    CHECK_EQ(buttons, 1);
    stage.click({ 20, 20 });
    CHECK_EQ(buttons, 2);
    CHECK(!stage.press("Nothing") && stage.find("Switch")->value == "1" && !stage.find("Off")->enabled);
}
TEST("a press that ends outside is not a click") {
    int   n = 0;
    Stage stage([&](Ui & ui) { n += ui.button({ 10, 10, 80, 24 }, "Press"); }, { 200, 100 }, kDark);
    stage.pointer({ 20, 20 });
    stage.send({ .kind = Event::Kind::down, .at = { 20, 20 }, .clicks = 1 });
    stage.send({ .kind = Event::Kind::move, .at = { 150, 90 } });
    stage.send({ .kind = Event::Kind::up, .at = { 150, 90 } });
    CHECK_EQ(n, 0);
}
TEST("an overlay hides the controls behind it") {
    int   behind = 0, front = 0;
    Stage stage([&](Ui & ui) {
        behind += ui.button({ 10, 10, 80, 24 }, "Behind");
        ui.overlay({ 0, 0, 100, 60 }, [&] { front += ui.button({ 10, 10, 80, 24 }, "Front"); });
    }, { 200, 100 }, kDark);
    stage.click({ 20, 20 });
    stage.click({ 20, 20 });
    CHECK(behind == 0 && front >= 1);
}
TEST("keys go to the first control that wants them") {
    int   find = 0, escape = 0;
    Stage stage([&](Ui & ui) {
        find += ui.command(key::k);
        escape += ui.key(key::escape);
    }, { 100, 100 }, kDark);
    stage.key(key::k, mod::right_cmd);
    stage.key(key::k);
    stage.key(key::escape);
    CHECK(find == 1 && escape == 1);
}
TEST("a card grows with an open picker") {
    bool  open = false;
    float height = 0;
    Stage stage([&](Ui & ui) {
        Column page(ui, { 0, 0, 400, 400 });
        page.card([&](Card & c) {
            c.picker({ "mic", "Microphone", {}, "Default" }, open);
            c.expand(open, [](Card & o) { o.option("One", "1", true), o.option("Two", "2", false); });
        });
        height = page.height();
    }, { 400, 400 }, kDark);
    const float closed = height;
    CHECK(stage.press("Microphone") && open);
    stage.advance(1);
    CHECK(height > closed + 2 * size::picker_row - 1 && stage.find("Two"));
    stage.press("Microphone");
    stage.advance(1);
    CHECK(std::abs(height - closed) < 1);
}
TEST("text layout") {
    const Font f{ .size = 13 };
    CHECK(text_width("", f) == 0 && text_width("mm", f) > text_width("m", f));
    const TextBlock one("one two three four five six", f, kWhite, 60), cut("one two three four five six", f, kWhite, 60, 0, 2);
    CHECK(one.lines() > 2 && cut.lines() == 2 && one.size().w <= 61);
    CHECK(!one.boxes(0, 3).empty());
}
TEST("a line ends at a space and not at a hyphen") {
    const Font f{ .size = 13 };
    const auto lines = [&](std::string_view text, std::string_view first) {
        const TextBlock b(text, f, kWhite, text_width(first, f) + 2);
        size_t second = 0;  // The byte where the second line starts.
        while (second < text.size()) {
            size_t end = second + 1;
            while (end < text.size() && (text[end] & 0xC0) == 0x80) ++end;
            if (const auto r = b.boxes(second, end); !r.empty() && r.front().y > 1) break;
            second = end;
        }
        return std::pair(b.lines(), second);
    };
    CHECK(lines("some lock-free queue", "some lock-") == std::pair(3, size_t{ 5 }));
    CHECK(lines("https://example.com/a-long-path", "https://example.com/a-").second > 2);  // A word that is longer than the line.
    CHECK(lines("音声入力のテスト", "音声入力").second == 12);
}
TEST("a picture of a page") {
    Stage stage([](Ui & ui) {
        ui.canvas().fill(ui.bounds(), rgb(0x102030));
        ui.canvas().text({ 0, 0, 100, 20 }, "Text", {}, kWhite);
    }, { 100, 20 }, kDark, 1);
    const auto pixels = stage.pixels();
    CHECK(pixels.size() == 2000 && std::ranges::count(pixels, pixels.back()) < 2000);
}

// The contrast of two colors, from 1 to 21, as the rules for the web count it.
static float contrast(Color a, Color b) {
    const auto  light = [](Color c) { return 0.2126f * to_light(c.r) + 0.7152f * to_light(c.g) + 0.0722f * to_light(c.b) + 0.05f; };
    const float x = light(a), y = light(b);
    return std::max(x, y) / std::min(x, y);
}
TEST("the text of each theme is easy to read") {
    for (const Skin skin : { Skin::holy, Skin::standard, Skin::blood })
        for (const bool dark : { true, false }) {
            const Theme t = make_theme(dark, skin);
            CHECK(t.skin == skin && t.dark == dark);
            for (const Color back : { t.window, t.page, t.card, t.sidebar_selection, t.list_selection, t.row_hover, t.button, t.button_on_card }) {
                CHECK(contrast(t.text, back) > 7 && contrast(t.text2, back) > 4.5f);
                CHECK(contrast(t.accent_ink, back) > 4.5f && contrast(t.text3, back) > 3.8f);
            }
            for (const Color back : { t.window, t.page, t.card, t.button }) CHECK(contrast(t.text3, back) > 4.5f);
            CHECK(contrast(t.accent_text, t.accent) > 4.1f && contrast(t.link(), t.card) > 3.7f);
            const auto [top, bottom] = title_gold(dark);  // Large letters need less.
            if (skin == Skin::holy) CHECK(contrast(top, t.page) > 3 && contrast(bottom, t.page) > 7);
        }
}
TEST("a title is gold in the Holy theme, and as wide as its box") {
    struct Seen {
        int  most_red = 0, blue = 0;  // Of the pixel with the most red.
        bool colored = false;
    };
    float      width = 0;
    const auto rows  = [&](Skin skin, std::string_view text, Rect box, Rect part) {
        Stage stage([&](Ui & ui) {
            ui.canvas().fill(ui.bounds(), ui.theme().page);
            ui.title(box, text);
            width = ui.title_width(text);
        }, { 300, 24 }, make_theme(true, skin));
        Seen       seen;
        const auto pixels = stage.pixels();
        const Color page  = stage.ui().theme().page;
        for (size_t y = size_t(part.y * 2); y < size_t(part.bottom() * 2); ++y)
            for (size_t x = size_t(part.x * 2); x < size_t(part.right() * 2); ++x) {
                const uint32_t p = pixels[y * 600 + x];
                const int      red = int(p & 255), blue = int(p >> 16 & 255);
                if (red > seen.most_red) seen.most_red = red, seen.blue = blue;
                seen.colored |= red > int(page.r * 255) + 40 && red - blue > 40;
            }
        return seen;
    };
    constexpr Rect kBox{ 0, 0, 200, 24 }, kTop{ 0, 5, 200, 4 }, kBottom{ 0, 14, 200, 4 };
    CHECK(!rows(Skin::standard, "Meetings", kBox, kBox).colored && !rows(Skin::blood, "Meetings", kBox, kBox).colored);
    const Seen top = rows(Skin::holy, "Meetings", kBox, kTop), bottom = rows(Skin::holy, "Meetings", kBox, kBottom);
    CHECK(top.most_red > 220 && bottom.most_red > 200);
    CHECK(top.blue > bottom.blue + 50 && bottom.colored);
    // The capitals are wide. A small box makes them smaller.
    CHECK(width > 80 && rows(Skin::holy, "Meetings", { 0, 0, width - 30, 24 }, { width - 28, 0, 40, 24 }).most_red < 60);
    CHECK(rows(Skin::holy, "Meetings", kBox, { width - 28, 0, 10, 24 }).most_red > 200);
}

TEST("a control in the title bar gets a complete click") {
    int    clicks = 0;
    Window window({ .size = { 300, 200 } }, [&](Ui & ui) { clicks += ui.button({ 200, 8, 80, 24 }, "Top"); });  // Nobody shows this window.
    // The window gets the events here, as it does from macOS, and not its view.
    const auto send = [&](NSEventType type, double x, double y) {
        NSWindow * const w = window.native();
        [w sendEvent:[NSEvent mouseEventWithType:type location:[w.contentView convertPoint:NSMakePoint(x, y) toView:nil] modifierFlags:0 timestamp:0 windowNumber:w.windowNumber context:nil eventNumber:0 clickCount:1 pressure:1]];
    };
    send(NSEventTypeLeftMouseDown, 240, 20), send(NSEventTypeLeftMouseUp, 240, 20);
    CHECK_EQ(clicks, 1);
    send(NSEventTypeLeftMouseDown, 240, 20), send(NSEventTypeLeftMouseDragged, 100, 150), send(NSEventTypeLeftMouseUp, 100, 150);
    CHECK_EQ(clicks, 1);
}
TEST("the text view and the glass of macOS have the place of their control") {
    std::string    text = "Hgjpq";
    Rect           field{ 20.3f, 30.66f, 190.86f, 50 }, clip{ 0, 0, 300, 200 }, pane{ 10, 100, 120, 44 };
    Window         window({ .size = { 300, 200 } }, [&](Ui & ui) {  // Nobody shows this window.
        ui.clip(clip, [&] { ui.text_field(field, text, { .font = { .size = 40 }, .boxed = false, .focus = true }); });
        ui.glass(pane, { .radius = 22 }, [] {});
    });
    NSView * const view = window.content();
    const auto     draw = [&] { [view cacheDisplayInRect:view.bounds toBitmapImageRep:[view bitmapImageRepForCachingDisplayInRect:view.bounds]]; };
    const auto     find = [](this const auto & self, NSView * in, NSString * name) -> NSView * {
        if ([in isKindOfClass:NSClassFromString(name)]) return in;
        for (NSView * v in in.subviews)
            if (NSView * const found = self(v, name)) return found;
        return nil;
    };
    draw();
    if (!CHECK(run_until([&] { return find(view, @"NSTextView") != nil; }))) return;
    const NSScrollView * const scroll = find(view, @"NSTextView").enclosingScrollView;
    CHECK(!scroll.hidden && scroll.documentView.frame.size.height >= 47);  // A click on each part of a letter moves the caret.
    field.x = 250.2f, draw();
    CHECK(!scroll.hidden);  // The edge of the window cuts the field.
    clip.h = 60, draw();
    CHECK(scroll.hidden);  // Our clip cannot cut a view of macOS.
    pane.w = 200, [view viewWillDraw];
    CHECK(NSEqualRects(find(view, @"CexPane").frame, NSMakeRect(0, 0, 200, 44)));
}

}  // namespace cex
