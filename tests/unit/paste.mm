#include "base/text.hpp"
#include "check.hpp"
#include "paste/auto_submit.hpp"
#include "paste_fakes.h"

#include <ranges>

namespace cex {
namespace {

struct PasteTest {
    PrivateClipboard clipboard;
    FakeHost         host;
    Paster           paster{ host };
    std::string      errors;

    PasteTest() { clipboard::copy("old"); }
    void paste(Paste p) {
        p.done = [this](const Result<> & r) { errors += r ? "ok " : r.error().message; };
        paster.paste(std::move(p));
    }
    [[nodiscard]] bool settles(double seconds = 5) const { return run_until([&] { return !paster.busy(); }, seconds); }
};

TEST("paste: the text goes out in the call, and the old clipboard comes back") {
    PasteTest t;
    t.host.delay = 0ms;
    t.paster.remember();
    wait(100ms);  // Another thread copies the clipboard during the dictation.
    const auto begin = Clock::now();
    t.paste({ .text = "Grüße 👋\nzwei" });
    CHECK_EQ(t.errors, "ok ");
    CHECK(t.clipboard.temporary() && !t.paster.taken());
    CHECK(run_until([&] { return t.paster.taken(); }, 0.2));
    CHECK_EQ(t.host.got, "Grüße 👋\nzwei");
    CHECK(t.settles());
    CHECK(Clock::now() - begin >= 500ms && Clock::now() - begin < 1s);
    CHECK_EQ(t.clipboard.text(), "old");
    CHECK(!t.clipboard.temporary() && !t.paster.taken());
}
TEST("paste: fast dictations arrive in order and keep the first clipboard") {
    PasteTest  t;
    const auto begin = Clock::now();
    for (const auto text : { "a", "b", "c" }) t.paster.remember(), t.paste({ .text = text });
    CHECK_EQ(t.host.got, "");
    CHECK(run_until([&] { return t.host.got == "abc"; }, 1) && Clock::now() - begin >= 160ms);
    CHECK(t.settles());
    CHECK_EQ(t.clipboard.text(), "old");

    // "a" goes out, "b" is the next one, and eight more can wait.
    t.host.got.clear();
    for (char c = 'a'; c <= 'k'; ++c) t.paste({ .text = std::string(1, c) });
    CHECK(t.settles());
    CHECK_EQ(t.host.got, "abdefghijk");
}
TEST("paste: the user copies something before the old clipboard is back") {
    PasteTest t;
    t.paste({ .text = "text" });
    wait(100ms);
    clipboard::copy("new");
    CHECK(!t.paster.taken() && t.settles(1));
    CHECK_EQ(t.clipboard.text(), "new");
    // The next dictation gives the new text back, also if the user copied it during the dictation.
    t.paster.remember();
    clipboard::copy("newer");
    t.paste({ .text = "text" });
    CHECK(t.settles());
    CHECK_EQ(t.clipboard.text(), "newer");
}
TEST("paste: the user copies something, and the next dictation starts before the old clipboard is back") {
    for (const bool nobody_reads : { true, false }) {
        PasteTest  t;
        const auto mode = nobody_reads ? Paste::Clipboard::restore : Paste::Clipboard::keep;
        t.host.reads    = !nobody_reads;
        t.paste({ .text = "one", .clipboard = mode });
        wait(100ms);
        clipboard::copy("new");
        t.paster.remember();
        CHECK(t.settles());
        CHECK_EQ(t.clipboard.text(), "new");
        t.host.got.clear(), t.host.reads = true;
        t.paste({ .text = "two" });
        CHECK(t.settles());
        CHECK_EQ(t.host.got, "two");
        CHECK_EQ(t.clipboard.text(), "new");
    }
}
TEST("paste: a slow app, and an app that takes nothing") {
    PasteTest t;
    t.host.delay = 900ms;
    t.paste({ .text = "late" });
    wait(700ms);
    CHECK(t.paster.busy() && t.host.got.empty());
    CHECK(t.settles());
    CHECK_EQ(t.host.got, "late");
    CHECK_EQ(t.clipboard.text(), "old");

    t.host.reads = false;
    t.paste({ .text = "nobody" });
    CHECK(t.settles());
    CHECK_EQ(t.clipboard.text(), "nobody");
    CHECK(t.clipboard.temporary());
    // The next paste gives it back.
    t.host.reads = true, t.host.delay = 1ms;
    t.paste({ .text = "x" });
    CHECK(t.settles());
    CHECK_EQ(t.clipboard.text(), "nobody");
}
TEST("paste: the next text waits until the app took the last one") {
    PasteTest t;
    t.host.delay     = 300ms;
    const auto begin = Clock::now();
    t.paste({ .text = "one " });
    t.paste({ .text = "two " });
    CHECK(run_until([&] { return t.host.got == "one two "; }, 1.5));
    CHECK(Clock::now() - begin > 600ms);
    CHECK(t.settles());
    CHECK_EQ(t.clipboard.text(), "old");
    // An app that takes nothing does not stop the next text for long.
    t.host.got.clear(), t.host.reads = false, t.host.delay = 1ms;
    t.paste({ .text = "nobody" });
    t.host.reads = true;
    t.paste({ .text = "three" });
    CHECK(run_until([&] { return t.host.got == "three"; }, 2.5));
    // Nobody knows when an app takes a file.
    CHECK(t.settles());
    t.host.got.clear(), t.host.delay = 300ms;
    const TempFolder dir;
    CHECK(write_file(dir / "a.txt", "x").has_value());
    t.paste({ .file = dir / "a.txt" });
    t.paste({ .text = "four" });
    CHECK(run_until([&] { return t.host.got == "<a.txt>four"; }, 1.5));
}
TEST("paste: keep the text on the clipboard, or only copy it") {
    PasteTest t;
    t.paste({ .text = "kept", .clipboard = Paste::Clipboard::keep });
    CHECK(run_until([&] { return t.paster.taken(); }, 0.4) && t.settles());
    CHECK_EQ(t.host.got, "kept");
    CHECK_EQ(clipboard::text(), "kept");  // Without the markers.
    t.paste({ .text = "copied", .clipboard = Paste::Clipboard::only });
    CHECK(!t.paster.busy());
    CHECK_EQ(clipboard::text(), "copied");
    CHECK_EQ(t.host.got, "kept");
}
TEST("paste: without the accessibility permission") {
    PasteTest t;
    t.host.trusted = false;
    t.paste({ .text = "text" });
    CHECK_EQ(t.errors, "Copied (allow Cex in Privacy & Security)");
    CHECK_EQ(clipboard::text(), "text");
    CHECK(!t.paster.busy() && !t.paster.undo());
}
TEST("paste: back to the app of the dictation") {
    PasteTest t;
    t.paste({ .text = "a", .app = "com.apple.Notes" });
    CHECK_EQ(t.errors, "ok ");
    t.host.select("com.example.other");
    t.paste({ .text = "b", .app = "com.apple.Notes" });
    t.paste({ .text = "c", .app = "com.apple.Notes" });
    CHECK(run_until([&] { return t.host.got == "abc"; }, 1));
    CHECK_EQ(t.host.app.bundle_id, "com.apple.Notes");
    CHECK(t.settles());

    t.errors.clear(), t.host.comes = false;
    t.paste({ .text = "slow", .app = "com.example.slow" });
    CHECK(run_until([&] { return !t.errors.empty(); }, 1));
    CHECK_EQ(t.errors, "Copied (could not return to app)");
    CHECK_EQ(clipboard::text(), "slow");
    t.errors.clear();
    t.paste({ .text = "closed", .app = "com.example.closed" });
    CHECK(run_until([&] { return !t.errors.empty(); }, 0.3));
    CHECK_EQ(clipboard::text(), "closed");
    CHECK_EQ(t.host.got, "abc");
}
TEST("paste: cancel") {
    PasteTest t;
    t.paste({ .text = "a" });
    t.paste({ .text = "b" });
    t.paster.cancel();
    t.paste({ .text = "c" });  // Not mixed with the first one.
    CHECK(t.settles());
    CHECK_EQ(t.host.got, "ac");
    CHECK_EQ(t.clipboard.text(), "old");
    t.host.comes = false;
    t.paste({ .text = "d", .app = "com.example.slow" });
    t.paster.cancel();
    CHECK(!t.paster.busy());
    wait(600ms);
    CHECK_EQ(t.clipboard.text(), "old");
    CHECK_EQ(t.errors, "ok ok ");
    {
        Paster short_life(t.host);
        short_life.paste({ .text = "e" });
        short_life.paste({ .text = "f" });
    }
    wait(600ms);
    CHECK_EQ(t.host.got, "ace");
}
TEST("paste: key by key into a remote desktop") {
    PasteTest t;
    t.host.select("com.microsoft.RDC.macos");
    t.paste({ .text = "aé👋\r\nb\nc\rd" });
    CHECK(run_until([&] { return !t.errors.empty(); }, 1));
    CHECK_EQ(t.host.got, "aé👋/b/c/d");
    CHECK(t.paster.taken() && t.settles());
    CHECK_EQ(t.clipboard.text(), "old");

    for (const bool other_app : { true, false }) {
        t.host.got.clear();
        const std::string text(200, 'x');
        t.paste({ .text = text });
        wait(150ms);
        other_app ? t.host.select("com.example.other") : t.paster.cancel();
        const auto n = t.host.got.size();
        CHECK(n > 1 && n < 60);
        CHECK(t.settles());
        CHECK_EQ(t.host.got.size(), n);
        CHECK_EQ(t.clipboard.text(), text);  // The user can paste it.
        clipboard::copy("old");
        t.host.select("com.apple.ScreenSharing");
    }
}
TEST("paste: a file") {
    PasteTest        t;
    const TempFolder dir;
    CHECK(write_file(dir / "a.txt", "x").has_value());
    t.paste({ .file = dir / "a.txt" });
    CHECK(run_until([&] { return t.host.got == "<a.txt>"; }, 1));
    CHECK(t.settles());
    CHECK_EQ(t.clipboard.text(), "old");
    // The user deleted it.
    t.errors.clear(), t.host.got.clear();
    t.paste({ .text = "text" });
    t.paste({ .file = dir / "b.txt" });
    CHECK(run_until([&] { return t.errors == "ok The file is gone"; }, 1));
    CHECK(t.settles());
    CHECK_EQ(t.host.got, "text");
    CHECK_EQ(t.clipboard.text(), "old");
}
TEST("paste: the clipboard has something that nobody can copy") {
    PasteTest  t;
    const auto promise = [&] {
        NSPasteboardItem * item = [NSPasteboardItem new];
        [item setString:@"name.png" forType:NSPasteboardTypeString];
        [item setString:@"public.png" forType:@"com.apple.pasteboard.promised-file-content-type"];
        [t.clipboard.board clearContents];
        [t.clipboard.board writeObjects:@[ item ]];
        return clipboard::change_count();
    };
    auto count = promise();
    t.paster.remember();
    t.paste({ .text = "short 👋" });
    CHECK(run_until([&] { return t.errors == "ok "; }, 1));
    CHECK(t.paster.taken() && t.host.keys == 1);
    CHECK_EQ(t.host.got, "short 👋");
    CHECK(t.settles());
    CHECK_EQ(clipboard::change_count(), count);
    // Some letters with each key press, but never a part of one.
    t.host.got.clear(), t.host.keys = 0;
    const std::string wide = "Grüße aus Zürich, 東京 und 👩‍💻👋🏽 überall";
    t.paste({ .text = wide });
    CHECK(run_until([&] { return t.host.got == wide; }, 0.5));
    CHECK(t.host.keys > 1 && t.host.keys <= 5);
    CHECK(t.settles());
    // The user selects another app, and the clipboard still does not change.
    t.host.got.clear();
    t.paste({ .text = std::string(1000, 'x') });
    wait(100ms);
    t.host.select("com.example.other");
    CHECK(t.settles());
    CHECK(t.host.got.size() > 20 && t.host.got.size() < 1000);
    CHECK_EQ(clipboard::change_count(), count);
    // A long text, or more than one line: with the clipboard, and then the part of the old content that Cex has.
    for (const std::string & text : { std::string(2000, 'x'), std::string("a\nb") }) {
        t.host.got.clear();
        promise();
        t.paste({ .text = text });
        CHECK(t.settles());
        CHECK_EQ(t.host.got, text);
        CHECK_EQ(t.clipboard.text(), "name.png");
        CHECK(![t.clipboard.board.types containsObject:@"com.apple.pasteboard.promised-file-content-type"]);
    }
    // The text must stay on the clipboard, or macOS does not permit the keys.
    count = promise();
    t.paste({ .text = "kept", .clipboard = Paste::Clipboard::keep });
    CHECK(t.settles());
    CHECK_EQ(clipboard::text(), "kept");
    promise();
    t.errors.clear(), t.host.trusted = false;
    t.paste({ .text = "text" });
    CHECK(run_until([&] { return !t.errors.empty(); }, 1));
    CHECK_EQ(t.errors, "Copied (allow Cex in Privacy & Security)");
    CHECK_EQ(clipboard::text(), "text");
}

// --- Return after the paste ---

TEST("auto submit: Return comes only if nothing happened") {
    enum class Event { none, key, app, same_app, nobody_reads, copy, password, cancel, page, no_page };
    struct Case {
        Event event;
        bool  sent;
    };
    for (const auto & [event, sent] : { Case{ Event::none, true }, Case{ Event::key, false }, Case{ Event::app, false }, Case{ Event::same_app, true }, Case{ Event::nobody_reads, false },
                                        Case{ Event::copy, false }, Case{ Event::password, false }, Case{ Event::cancel, false }, Case{ Event::page, true }, Case{ Event::no_page, false } }) {
        PasteTest  t;
        uint64_t   activity = 5;
        int        changes = 0, returns = 0;
        const auto page = [&](auto, auto) -> std::unique_ptr<Element> { return nullptr; };
        Screen     screen(page);
        AutoSubmit submit(t.host, t.paster, screen, [&] { return activity; });
        const auto _ = submit.changed.connect([&] { ++changes; });
        t.host.reads = event != Event::nobody_reads;
        const auto released = Clock::now();
        t.paster.paste({ .text = "hi", .done = [&](const Result<> &) {
            submit.schedule({ .app = "com.apple.Notes", .page = event == Event::no_page ? "https://a.b/" : "", .released = released, .activity = 5 }, [&] { ++returns; });
        } });
        CHECK(submit.waits());
        wait(100ms);
        if (event == Event::key) ++activity;
        if (event == Event::app) t.host.select("com.example.other"), t.host.select("com.apple.Notes");
        if (event == Event::same_app) t.host.front(t.host.app);
        if (event == Event::copy) clipboard::copy("new");
        if (event == Event::password) t.host.secure = true;
        if (event == Event::cancel) submit.cancel();
        CHECK(run_until([&] { return !submit.waits(); }, 1));
        if (sent) CHECK(Clock::now() - released >= 380ms && Clock::now() - released < 480ms);
        CHECK_EQ(changes, 2);
        CHECK_EQ(returns, int(sent));
        CHECK_EQ(t.host.got, std::string(event == Event::nobody_reads ? "" : "hi") + (sent ? "<return>" : ""));
    }
}
TEST("auto submit: not after an action of the user, and not too early") {
    PasteTest  t;
    uint64_t   activity = 5;
    Screen     screen([](auto, auto) { return nullptr; });
    AutoSubmit submit(t.host, t.paster, screen, [&] { return activity; });
    submit.schedule({ .app = "com.apple.Notes", .released = Clock::now(), .activity = 4 });
    submit.schedule({ .app = "com.example.other", .released = Clock::now(), .activity = 5 });
    submit.schedule({ .app = "", .released = Clock::now(), .activity = 5 });
    CHECK(!submit.waits());
    // The transcription was slow.
    t.paste({ .text = "hi" });
    const auto pasted = Clock::now();
    submit.schedule({ .app = "com.apple.Notes", .released = pasted - 2s, .activity = 5 });
    CHECK(run_until([&] { return !submit.waits(); }, 1));
    CHECK(Clock::now() - pasted >= 100ms && Clock::now() - pasted < 200ms);
    CHECK_EQ(t.host.got, "hi<return>");
    CHECK(t.settles());
}

// --- The screen ---

template <class T> T answer(Task<T> (Screen::*question)(), const FakeElement & focus) {
    Screen           screen([&](auto, auto) { return std::make_unique<FakeElement>(focus); });
    std::optional<T> out;
    start([](Task<T> task, std::optional<T> & to) -> Task<> { to = co_await std::move(task); }((screen.*question)(), out));
    CHECK(run_until([&] { return out.has_value(); }));
    return *out;
}

TEST("screen: the text next to the caret") {
    FakeElement e;
    const auto  read = [&] { return answer(&Screen::text, e); };
    e.texts["AXValue"] = u"Hello, wörld 👋 again";
    e.at               = 13;
    CHECK_EQ(read().before, "Hello, wörld ");
    CHECK_EQ(read().after, "👋 again");
    CHECK(read().knows_caret && read().title.empty());
    e.at = 14;  // Inside of the emoji.
    CHECK_EQ(read().before, "Hello, wörld ");
    CHECK_EQ(read().after, " again");
    e.at = 0;
    CHECK_EQ(read().before, "");
    CHECK_EQ(read().after, "Hello, wörld 👋 again");

    // Without ranges: the same answers from the whole text.
    e.ranges = false;
    CHECK_EQ(read().after, "Hello, wörld 👋 again");
    e.at = 13;
    CHECK_EQ(read().before, "Hello, wörld ");
    e.at = 500;
    CHECK_EQ(read().before, "Hello, wörld 👋 again");
    e.at.reset();
    CHECK_EQ(read().before, "Hello, wörld 👋 again");
    CHECK(!read().knows_caret);

    e.ranges = true, e.at = 1000, e.texts["AXValue"] = std::u16string(3000, u'x');
    CHECK_EQ(read().before.size(), 384u);
    CHECK_EQ(read().after.size(), 128u);
    e.elements["AXWindow"] = std::make_shared<FakeElement>();
    const_cast<FakeElement &>(*e.elements["AXWindow"]).texts["AXTitle"] = u"Notes — " + std::u16string(1000, u'é');
    CHECK(read().title.starts_with("Notes — é") && read().title.size() <= 512 && valid_utf8(read().title));

    e.texts["AXSubrole"] = u"AXSecureTextField";
    CHECK(read().before.empty() && read().title.empty() && !read().knows_caret);
    CHECK_EQ(answer(&Screen::text, FakeElement()).before, "");
}
TEST("screen: a field for text") {
    const auto field = [](const char16_t * role, bool writable = false) {
        FakeElement e;
        e.texts["AXRole"] = role, e.writable = writable;
        return answer(&Screen::in_text_field, e);
    };
    CHECK(field(u"AXTextField") && field(u"AXTextArea") && field(u"AXComboBox") && field(u"AXSearchField") && field(u"AXWebArea", true));
    CHECK(!field(u"AXButton") && !field(u"AXWebArea"));
}

struct PageElement {
    const char16_t * role = nullptr;
    const char16_t * url  = nullptr;
};
std::string page(std::initializer_list<PageElement> path, const char16_t * document = nullptr) {
    std::shared_ptr<FakeElement> e;
    for (const auto & [role, url] : path | std::views::reverse) {
        auto child = std::make_shared<FakeElement>();
        if (role) child->texts["AXRole"] = role;
        if (url) child->texts["AXURL"] = url;
        if (e) child->elements["AXParent"] = e;
        e = child;
    }
    if (document) {
        auto window = std::make_shared<FakeElement>();
        window->texts["AXDocument"] = document;
        e->elements["AXWindow"]     = window;
    }
    return answer(&Screen::page_url, *e);
}
TEST("screen: the address of the page") {
    CHECK_EQ(page({ { u"AXTextArea" }, { u"AXGroup" }, { u"AXWebArea", u"https://github.com/hex" }, { u"AXGroup" }, { u"AXWindow" } }), "https://github.com/hex");
    // A frame in a page.
    CHECK_EQ(page({ { u"AXWebArea", u"https://ads.example/x" }, { u"AXGroup" }, { u"AXWebArea", u"https://news.example/" }, { u"AXApplication" } }), "https://news.example/");
    CHECK_EQ(page({ { u"AXWebArea", u"https://ads.example/x" }, { u"AXWebArea", u"about:blank" }, { u"AXWindow" } }), "");
    CHECK_EQ(page({ { u"AXWebArea", u"https://ads.example/x" }, { u"AXWebArea" }, { u"AXWindow" } }), "");
    // The way up ends before the window, so the page can be a frame.
    CHECK_EQ(page({ { u"AXWebArea", u"https://ads.example/x" }, { u"AXGroup" } }), "");
    CHECK_EQ(page({ { u"AXWebArea", u"https://ads.example/x" }, {} }, u"https://news.example/a"), "https://news.example/a");
    CHECK_EQ(page({ { u"AXTextArea" }, { u"AXWindow" } }, u"https://news.example/a"), "https://news.example/a");
    CHECK_EQ(page({ { u"AXTextArea" }, { u"AXWindow" } }, u"file:///Users/me/secret.txt"), "");
    // An address without its secrets.
    const auto clean = [](const std::u16string & url) { return page({ { u"AXWebArea", url.c_str() }, { u"AXWindow" } }); };
    CHECK_EQ(clean(u"HTTPS://Me:Secret@Mail.Example.COM:8443/Inbox?token=1#top"), "https://mail.example.com:8443/Inbox");
    CHECK_EQ(clean(u"http://example.com?q=1"), "http://example.com");
    CHECK_EQ(clean(u"https://example.com/a?redirect=http://b/"), "https://example.com/a");
    CHECK_EQ(clean(u"https:///path"), "");
    CHECK_EQ(clean(u"javascript:alert(1)//://"), "");
    CHECK_EQ(clean(u"https://exa\nmple.com/"), "");
    CHECK_EQ(clean(u"https://example.com/" + std::u16string(1100, u'a')), "https://example.com");
    CHECK_EQ(clean(u"https://example.com/" + std::u16string(5000, u'a')), "");
    CHECK_EQ(clean(u"https://" + std::u16string(1100, u'a')), "");
}

}  // namespace
}  // namespace cex
