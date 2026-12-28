#include "base/files.hpp"
#include "base/paths.hpp"
#include "check.hpp"
#include "menu/menu.hpp"
#include "ui/window.hpp"

#import <AppKit/AppKit.h>
#import <objc/message.h>

namespace cex {
using namespace ui;
using namespace std::chrono_literals;

namespace {

using Dictation = Activity::Dictation;

// One line for each item: "> Speech Model [waveform.badge.mic]". A gray item is in brackets.
void describe(const std::vector<MenuItem> & items, std::vector<std::string> & out, const std::string & before = "") {
    for (const MenuItem & i : items) {
        if (i.separator) {
            out.push_back(before + "---");
            continue;
        }
        const bool  gray  = !i.enabled || (!i.action && i.children.empty() && !i.view);
        std::string title = gray ? "(" + i.title + ")" : i.title;
        out.push_back(before + (i.checked ? "* " : i.view ? "= " : "") + title + (i.symbol.empty() ? "" : " [" + i.symbol + "]"));
        describe(i.children, out, before + "    ");
    }
}
std::string describe(const std::vector<MenuItem> & items) {
    std::vector<std::string> lines;
    describe(items, lines);
    return join(lines, "\n");
}
const MenuItem * find(const std::vector<MenuItem> & items, std::string_view title) {
    for (const MenuItem & i : items) {
        if (i.title == title && !i.separator) return &i;
        if (const MenuItem * child = find(i.children, title)) return child;
    }
    return nullptr;
}

// The settings, a state, and the names of the actions that ran.
struct Menu {
    TempFolder               folder;
    SettingsStore            settings{ folder / "settings.json" };
    std::vector<std::string> done;
    MenuState                state{ .models = { { "/m/p.gguf", "Parakeet 0.6B", true }, { "/m/c.gguf", "Cohere 2.0" } }, .microphones = { { "studio", "Studio Display Mic" } }, .last = "Hello world.",
                                    .transcripts = { "Hello world.", "First\tline\nwith newline" } };
    MenuActions              actions = {
        .open             = [this](Tab t) { did("open", name_of(t)); },
        .toggle_dictation = does("dictation"), .transcribe_file = does("transcribe"), .paste_last = does("paste"), .open_picker = does("picker"), .toggle_pause = does("pause"),
        .press_update     = does("update"), .quit = does("quit"), .stop_meeting = does("stop meeting"), .stop_movie = does("stop movie"),
        .capture_area     = does("area"), .capture_window = does("window"), .capture_screen = does("screen"), .copy_text = does("text"), .record_screen = does("record"), .annotate = does("annotate"),
        .select_model     = with("model"), .open_capture = with("show"), .copy_capture = with("copy file"), .pin_capture = with("pin"), .restore_capture = with("restore"),
        .open_folder      = [this](bool movies) { did("folder", movies ? "movies" : "pictures"); },
        .picture          = [this](const MenuState::Capture & c, auto ready) {
            did("picture", c.path);
            ready(ui::Image::draw({ 36, 24 }, 2, [](Canvas & to) { to.fill({ 0, 0, 36, 24 }, rgb(0x3366cc)); }));
        },
        .copy             = with("copy"), .open_url = with("url"),
        .set_starts_at_login = [this](bool on) { did("login", on ? "on" : "off"); },
    };

    void                              did(std::string_view what, std::string_view with = {}) { done.push_back(std::string(what) + (with.empty() ? "" : " ") + std::string(with)); }
    std::function<void()>             does(std::string what) { return [this, what] { did(what); }; }
    std::function<void(const std::string &)> with(std::string what) { return [this, what](const std::string & s) { did(what, s); }; }
    std::vector<MenuItem>             items() { return menu_items(settings, state, actions); }
    // Selects an item and returns what it did.
    std::string press(std::string_view title) {
        const auto       all  = items();
        const MenuItem * item = find(all, title);
        if (!item || !item->enabled || !item->action) return "nothing";
        done.clear();
        item->action();
        return join(done, ", ");
    }
};

MenuState::Capture capture(std::string path, std::string size) { return { .path = path, .size = std::move(size), .modified_ms = 1, .movie = path.ends_with(".mp4") || path.ends_with(".mov") }; }

}  // namespace

TEST("the status line") {
    const MenuState ready{ .models = { { "a", "Parakeet 0.6B", true }, { "b", "Cohere 2.0" } } };
    const auto      line = [&](auto change) {
        MenuState s = ready;
        change(s);
        return status_line(s);
    };
    using Model = MenuState::Model;
    CHECK_EQ(line([](auto &) {}), "Ready · Parakeet 0.6B");
    CHECK_EQ(line([](auto & s) { s.activity.dictation = Dictation::listening; }), "Listening… · Parakeet 0.6B");
    CHECK_EQ(line([](auto & s) { s.activity.dictation = Dictation::transcribing; }), "Transcribing… · Parakeet 0.6B");
    CHECK_EQ(line([](auto & s) { s.activity.dictation = Dictation::error; }), "Error · Parakeet 0.6B");
    CHECK_EQ(line([](auto & s) { s.model = Model::loading; }), "Warming Parakeet 0.6B…");
    CHECK_EQ(line([](auto & s) { s.model = Model::failed; }), "Model unavailable");
    CHECK_EQ(line([](auto & s) { s.models[0].selected = false; }), "No speech model selected");
    CHECK_EQ(line([](auto & s) { s.models.clear(); }), "No speech model installed");
    CHECK_EQ(line([](auto & s) { s.secure_input = true, s.model = Model::loading; }), "Secure Input active · Hotkeys paused by macOS");
    CHECK_EQ(line([](auto & s) { s.paused = s.secure_input = true; }), "Shortcuts paused · Parakeet 0.6B");
    CHECK_EQ(line([](auto & s) { s.paused = true, s.model = Model::failed; }), "Shortcuts paused · No speech model");
    CHECK_EQ(line([](auto & s) { s.paused = true, s.models.clear(); }), "Shortcuts paused · No speech model");
    CHECK_EQ(line([](auto & s) { s.paused = true, s.activity.meeting = 3'723s; }), "Recording meeting · 1:02:03");
}

TEST("the icon shows what the app does") {
    using enum StatusLook::Icon;
    const auto look = [](Activity a, auto change) {
        Settings s;
        change(s);
        return status_look(s, a);
    };
    const auto same = [](Settings &) {};
    const auto hide = [](Settings & s) { s.hide_menu_bar_icon = true; };
    CHECK(look({}, same) == StatusLook());
    CHECK(look({ .dictation = Dictation::listening }, same) == StatusLook(recording));
    CHECK(look({ .dictation = Dictation::transcribing }, same) == StatusLook(idle));
    CHECK(look({ .dictation = Dictation::error }, same) == StatusLook(error));
    CHECK(look({ .movie = 83s }, same) == StatusLook(movie, " 01:23"));
    CHECK(look({ .movie = 83s, .meeting = 5s, .busy_meeting = true }, same) == StatusLook(movie, " 01:23"));
    CHECK(look({ .dictation = Dictation::listening, .movie = 83s }, same) == StatusLook(recording, " 01:23"));
    CHECK(look({ .meeting = 754s, .busy_meeting = true }, same) == StatusLook(recording, " 12:34"));
    CHECK(look({ .meeting = 754s, .busy_meeting = true }, [](Settings & s) { s.hide_meeting_menu_bar_timer = true; }) == StatusLook(idle));
    CHECK(look({ .meeting = 754s, .busy_meeting = true }, [](Settings & s) { s.meetings_indicator = false; }) == StatusLook(idle));
    CHECK(look({ .call = true }, same) == StatusLook(call));
    CHECK(look({ .busy_meeting = true, .call = true }, same) == StatusLook(idle));

    // The user can hide the icon. But a recording must have a place where the user can stop it.
    CHECK(!look({}, hide).visible && !look({ .dictation = Dictation::listening }, hide).visible && !look({ .call = true }, hide).visible);
    CHECK(look({ .busy_meeting = true }, hide).visible && look({ .movie = 0s }, hide).visible);
}

TEST("the items of the menu") {
    Menu m;
    CHECK_EQ(describe(m.items()), R"((Ready · Parakeet 0.6B)
Start Dictation (Hold / 2x ⌥ to dictate) [waveform]
Transcribe Audio File… [waveform.circle]
Annotate Screen… [pencil.tip.crop.circle]
---
Paste Last Transcript [doc.on.clipboard]
Paste Last Picker… [list.bullet]
Copy Last Transcript [text.alignleft]
Recent Transcripts [clock.arrow.circlepath]
    Hello world.
    First line with newline
---
Speech Model [waveform.badge.mic]
    * Parakeet 0.6B
    Cohere 2.0
Microphone [mic]
    * System Default
    Studio Display Mic
* Smart Cleanup
Sound Effects
Pause Shortcuts [pause.circle]
---
Meetings… [mic]
History [clock.arrow.circlepath]
Vocabulary [text.book.closed]
---
Take Screenshot [viewfinder]
Copy Text (OCR) [text.viewfinder]
Record Screen [video]
More Capture
    Capture Area [rectangle.dashed]
    Capture Window [macwindow]
    Capture Full Screen [display]
    ---
    (Restore Last Capture) [arrow.uturn.backward.square]
    Screenshot History… [clock.arrow.circlepath]
    Open Screenshots Folder [folder]
    Open Recordings Folder [folder]
---
Appearance
Settings…
Launch at Login
---
Quit Cex)");

    // Everything runs, and there is no text to paste.
    (void) m.settings.update([](Settings & s) { s.cleanup_enabled = false, s.sfx_preset = Sound::felt, s.mic_uid = "studio"; });
    m.state.activity                = { .dictation = Dictation::listening, .movie = 83s, .meeting = 5s, .busy_meeting = true, .call = true };
    m.state.microphones[0].selected = m.state.paused = m.state.starts_at_login = true;
    m.state.last                                     = "";
    m.state.transcripts.clear();
    m.state.models.clear();
    m.state.events   = { { "Standup", "now", "https://meet.example/a" }, { "A very long name of a meeting that the menu cannot show", "in 1h 30m", "" },
                         { "Three", "in 2h", "" }, { "Four", "in 3h", "" } };
    m.state.captures = { capture("/p/Hex Screenshot 2026-12-21 at 10.00.00.png", "12 KB"), capture("/p/Cex Recording Two.mp4", "2.0 MB"), capture("/p/three.jpeg", "4 KB"),
                         capture("/p/four.png", "4 KB") };
    m.state.update   = "Restart to Update";
    CHECK_EQ(describe(m.items()), R"((Recording screen · 01:23)
Stop Screen Recording [stop.circle.fill]
---
(Recording meeting · 00:05)
Stop Meeting Recording [stop.circle]
Stop Dictation [waveform]
Transcribe Audio File… [waveform.circle]
Annotate Screen… [pencil.tip.crop.circle]
---
(Paste Last Transcript) [doc.on.clipboard]
Paste Last Picker… [list.bullet]
(Copy Last Transcript) [text.alignleft]
---
Microphone [mic]
    System Default
    * Studio Display Mic
Smart Cleanup
* Sound Effects
* Resume Shortcuts [play.circle]
---
(Upcoming)
Standup · now
A very long name of a meeting that the… · in 1h 30m
Three · in 2h
---
Meetings… [mic]
History [clock.arrow.circlepath]
Vocabulary [text.book.closed]
---
Take Screenshot [viewfinder]
Copy Text (OCR) [text.viewfinder]
More Capture
    Capture Area [rectangle.dashed]
    Capture Window [macwindow]
    Capture Full Screen [display]
    ---
    Restore Last Capture [arrow.uturn.backward.square]
    Screenshot History… [clock.arrow.circlepath]
    Open Screenshots Folder [folder]
    Open Recordings Folder [folder]
---
= 2026-12-21 at 10.00.00.png
= Two.mp4
= three.jpeg
View History
---
Appearance
Settings…
* Launch at Login
(Restart to Update)
---
Quit Cex)");
    CHECK(find(m.items(), "Stop Screen Recording")->red);

    // Without captures, a call, and more text than the menu shows.
    (void) m.settings.update([](Settings & s) { s.capture_enabled = false; });
    m.state = { .activity = { .call = true }, .models = {}, .transcripts = std::vector<std::string>(9, std::string(60, 'a')) };
    const auto items = m.items();
    CHECK(find(items, "Call Detected · Meetings…") && !find(items, "Take Screenshot") && !find(items, "Annotate Screen…"));
    CHECK_EQ(find(items, "Recent Transcripts")->children.size(), 5u);
    CHECK_EQ(find(items, "Recent Transcripts")->children[0].title, std::string(52, 'a') + "…");
}

TEST("each item does its work") {
    Menu m;
    m.state.activity        = { .movie = 1s, .meeting = 1s };
    m.state.captures        = { capture("/p/a.png", "1 KB") };
    m.state.events          = { { "Standup", "now", "https://meet.example/a" }, { "Lunch", "in 5m", "" } };
    m.state.update          = "Check for Updates…";
    m.state.can_update      = true;
    const std::pair<std::string_view, std::string_view> all[] = {
        { "Stop Screen Recording", "stop movie" }, { "Stop Meeting Recording", "stop meeting" }, { "Start Dictation (Hold / 2x ⌥ to dictate)", "dictation" },
        { "Transcribe Audio File…", "transcribe" }, { "Annotate Screen…", "annotate" }, { "Paste Last Transcript", "paste" }, { "Paste Last Picker…", "picker" }, { "Copy Last Transcript", "copy Hello world." },
        { "First line with newline", "copy First\tline\nwith newline" }, { "Cohere 2.0", "model /m/c.gguf" }, { "Pause Shortcuts", "pause" }, { "Standup · now", "url https://meet.example/a" },
        { "Lunch · in 5m", "open meetings" }, { "Meetings…", "open meetings" }, { "History", "open history" }, { "Vocabulary", "open vocabulary" }, { "Take Screenshot", "area" },
        { "Copy Text (OCR)", "text" }, { "Capture Area", "area" }, { "Capture Window", "window" }, { "Capture Full Screen", "screen" }, { "Restore Last Capture", "restore /p/a.png" },
        { "Screenshot History…", "open captures" }, { "Open Screenshots Folder", "folder pictures" }, { "Open Recordings Folder", "folder movies" }, { "View History", "open captures" },
        { "Appearance", "open appearance" }, { "Settings…", "open general" }, { "Launch at Login", "login on" }, { "Check for Updates…", "update" }, { "Quit Cex", "quit" },
    };
    for (const auto & [title, did] : all) CHECK_EQ(m.press(title), did);
    m.state.activity.movie.reset();
    CHECK_EQ(m.press("Record Screen"), "record");

    // These items change a setting.
    m.press("Smart Cleanup"), m.press("Sound Effects"), m.press("Studio Display Mic");
    CHECK(!m.settings->cleanup_enabled && m.settings->sfx_preset == Sound::thock && m.settings->mic_uid == "studio");
    m.press("Smart Cleanup"), m.press("Sound Effects"), m.press("System Default");
    CHECK(m.settings->cleanup_enabled && m.settings->sfx_preset == Sound::off && m.settings->mic_uid.empty());

    // The menu shows a shortcut for the paste only if it is the right one.
    CHECK_EQ(find(m.items(), "Paste Last Transcript")->key, "v");
    (void) m.settings.update([](Settings & s) { s.paste_last_hotkey.reset(); });
    CHECK_EQ(find(m.items(), "Paste Last Transcript")->key, "");
}

TEST("the row of a capture") {
    for (const bool dark : { true, false }) {
        Menu m;
        m.state.captures            = { capture("/p/Cex Screenshot 2026-12-28 at 14.03.22.png", "248 KB"), capture("/p/Cex Recording 2026-12-28 at 14.10.01.mp4", "1.5 MB") };
        m.state.captures[0].picture = std::make_shared<ui::Image>(ui::Image::draw({ 72, 40 }, 1, [](Canvas & c) { c.fill({ 0, 0, 72, 40 }, { rgb(0x2b5876), rgb(0x4e4376) }); }));
        const auto items = m.items();
        const auto row   = [&](std::string_view title) {
            return [view = find(items, title)->view](Ui & ui) {
                if (const auto action = view(ui)) action();
            };
        };
        Stage picture(row("2026-12-28 at 14.03.22.png"), { 272, 40 }, make_theme(dark, false)), movie(row("2026-12-28 at 14.10.01.mp4"), { 272, 40 }, make_theme(dark, false));
        CHECK(picture.find("2026-12-28 at 14.03.22.png, 248 KB · PNG") && picture.find("Copy") && picture.find("Pin to screen"));
        CHECK(movie.find("2026-12-28 at 14.10.01.mp4, 1.5 MB · MP4") && movie.find("Copy") && !movie.find("Pin to screen"));

        const std::string file = "/p/Cex Screenshot 2026-12-28 at 14.03.22.png";
        const std::pair<Point, std::string> places[] = { { { 249, 20 }, "copy file " }, { { 223, 20 }, "pin " }, { { 100, 20 }, "show " }, { { 30, 20 }, "show " } };
        for (const auto & [at, did] : places) {
            m.done.clear();
            picture.click(at);
            CHECK_EQ(join(m.done, ", "), did + file);
        }
        m.done.clear();
        movie.click({ 223, 20 });  // There is no button to pin a movie.
        CHECK_EQ(join(m.done, ", "), "show /p/Cex Recording 2026-12-28 at 14.10.01.mp4");

        if (const auto folder = environment("CEX_PICTURES"); !folder.empty()) {
            movie.pointer({ -9, -9 });
            CHECK(movie.save_png(std::format("{}/menu-movie{}.png", folder, dark ? "" : "-light")));
            picture.pointer({ 249, 20 });
            CHECK(picture.save_png(std::format("{}/menu-picture{}.png", folder, dark ? "" : "-light")));
        }
    }
}

TEST("the menu exists while it is open") {
    Menu m;
    (void) m.settings.update([](Settings & s) { s.hide_menu_bar_icon = true; });  // So macOS does not show an icon.
    Activity   now;
    int        asked = 0;
    m.state.captures = { capture("/p/a.png", "1 KB"), capture("/p/b.mp4", "2 MB"), capture("/p/c.png", "3 KB"), capture("/p/d.png", "4 KB") };
    StatusItem     item(m.settings, { .activity = [&] { return now; }, .menu = [&] { return ++asked, m.state; } }, m.actions);
    NSMenu * const menu = item.menu();
    CHECK(menu.numberOfItems == 0 && asked == 0);

    const auto open = [&] { [menu.delegate menuNeedsUpdate:menu]; };
    open();
    CHECK(asked == 1 && [menu itemWithTitle:@"Quit Cex"] && !menu.itemArray[0].enabled);
    CHECK_EQ(join(m.done, ", "), "picture /p/a.png, picture /p/b.mp4, picture /p/c.png");
    NSMenuItem * const pause = [menu itemWithTitle:@"Pause Shortcuts"];
    reinterpret_cast<void (*)(id, SEL, id)>(objc_msgSend)(pause.target, pause.action, pause);
    CHECK(run_until([&] { return m.done.back() == "pause"; }));

    // The items go away, but the pictures stay for the next time.
    [menu.delegate menuDidClose:menu];
    CHECK(menu.numberOfItems > 0);
    CHECK(run_until([&] { return menu.numberOfItems == 0; }));
    m.done.clear();
    m.state.captures[1].modified_ms = 2;
    open();
    CHECK_EQ(join(m.done, ", "), "picture /p/b.mp4");
    CHECK(asked == 2);
    [menu.delegate menuDidClose:menu];
}

}  // namespace cex
