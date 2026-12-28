#include "check.hpp"
#include "ui/page.hpp"

#import <AppKit/AppKit.h>

#include "ui/window.hpp"

namespace cex {
using namespace ui;

static const Theme kDark = make_theme(true, false);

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
