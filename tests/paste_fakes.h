// The other apps and the clipboard for the tests of the modules `paste` and `dictation`.
#pragma once
#include "base/text.hpp"
#include "check.hpp"
#include "paste/host.hpp"
#include "paste/screen.hpp"

#import <AppKit/AppKit.h>
#include <map>

namespace cex {

// A clipboard of its own, so no test touches the clipboard of the user.
struct PrivateClipboard {
    NSPasteboard * board = [NSPasteboard pasteboardWithUniqueName];
    PrivateClipboard() { setenv("CEX_CLIPBOARD", board.name.UTF8String, 1); }
    ~PrivateClipboard() {
        unsetenv("CEX_CLIPBOARD");
        [board releaseGlobally];
    }
    [[nodiscard]] std::string text() const { return [board stringForType:NSPasteboardTypeString].UTF8String ?: ""; }
    [[nodiscard]] bool        temporary() const { return [board.types containsObject:@"org.nspasteboard.TransientType"]; }
};

// The app in front. It reads the clipboard some time after ⌘V.
struct FakeHost final : PasteHost {
    std::string               got;  // What the app shows.
    AppInfo                   app{ "Notes", "com.apple.Notes", 7 };
    bool                      trusted = true, secure = false, reads = true, comes = true;
    std::chrono::milliseconds delay   = 1ms;
    int                       keys    = 0;  // How many key presses typed a text.
    Signal<const AppInfo &>   front;
    Alive                     alive;

    void prepare() override {}
    bool press(KeyCode letter, Mods held) override {
        if (!trusted) return false;
        if (letter == key::enter) got += held == mod::shift ? "/" : "<return>";
        else if (letter == key::z) got += "<undo>";
        else if (letter != key::v || held != mod::cmd) got += "<wrong key>";
        else if (reads) after(delay, [this, w = alive.weak()] {
            if (w.expired()) return;
            NSPasteboard * board = [NSPasteboard pasteboardWithName:@(getenv("CEX_CLIPBOARD"))];
            if (NSURL * file = [NSURL URLFromPasteboard:board]) got += std::format("<{}>", file_name(file.path.UTF8String));
            else got += [board stringForType:NSPasteboardTypeString].UTF8String ?: "";
        });
        return true;
    }
    bool type(std::string_view text) override {
        CHECK(!text.empty() && text.size() <= 20 && valid_utf8(text));
        keys += trusted;
        return trusted && (got += text, true);
    }
    bool secure_input() override { return secure; }
    AppInfo      front_app() override { return app; }
    Subscription on_front_app(Fn<void(const AppInfo &)> f) override { return front.connect(std::move(f)); }
    bool         activate(const std::string & id) override {
        if (comes) after(20ms, [this, id, w = alive.weak()] { w.expired() ? void() : select(id); });
        return id != "com.example.closed";
    }
    void select(const std::string & id) { app = { id, id, app.pid + 1 }, front(app); }
    void keep_on_clipboard(std::string_view text) override { mac_paste_host()->keep_on_clipboard(text); }
};

// A control of the app in front.
struct FakeElement final : Element {
    std::map<std::string, std::u16string>                     texts;
    std::map<std::string, std::shared_ptr<const FakeElement>> elements;
    std::optional<int64_t>                                    at;  // The caret.
    bool                                                      ranges = true, writable = false;

    std::optional<std::u16string> text(const char * name) override { return texts.contains(name) ? std::optional(texts[name]) : std::nullopt; }
    std::optional<std::u16string> text(int64_t from, int64_t count) override {
        const auto & all    = texts["AXValue"];
        const bool   inside = from >= 0 && count >= 0 && from + count <= int64_t(all.size());
        return ranges && inside ? std::optional(all.substr(from, count)) : std::nullopt;
    }
    std::optional<int64_t>   length() override { return ranges ? std::optional(int64_t(texts["AXValue"].size())) : std::nullopt; }
    std::optional<int64_t>   caret() override { return at; }
    bool                     can_move_caret() override { return writable; }
    std::unique_ptr<Element> element(const char * name) override { return elements.contains(name) ? std::make_unique<FakeElement>(*elements[name]) : nullptr; }
};

inline void wait(std::chrono::milliseconds time) {
    const auto end = Clock::now() + time;
    run_until([&] { return Clock::now() > end; });
}

}  // namespace cex
