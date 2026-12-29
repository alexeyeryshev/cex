#include "main_window.hpp"

#include "base/text.hpp"

#include <ranges>

namespace cex {
using namespace ui;

namespace {
// A page that counts what happens to it.
struct TestPane final : Pane {
    struct Log {
        int                      made = 0, alive = 0, shown = 0, hidden = 0;
        std::vector<std::string> revealed, ran;
    };
    Log & log;
    bool  on = false;
    explicit TestPane(Log & l) : log(l) { ++log.made, ++log.alive; }
    ~TestPane() override { --log.alive; }
    void draw(Ui & ui, Rect page) override {
        page_header(ui, page, "Test");
        page_body(ui, page, [&](Column & c) {
            c.card([&](Card & card) {
                card.row_toggles = true;
                for (int i = 0; i < 30; ++i)
                    if (card.toggle({ "mic", std::format("Row {}", i) }, on)) on = !on;
            });
        });
    }
    void shown() override { ++log.shown; }
    void hidden() override { ++log.hidden; }
    void reveal(std::string_view title) override { log.revealed.emplace_back(title); }
    [[nodiscard]] std::vector<Findable> findable() const override { return { { .title = "Row 25", .symbol = "mic", .keywords = "microphone" } }; }
    [[nodiscard]] std::vector<Findable> find(std::string_view query) const override {
        const auto open = [this](const char * what) { return [this, what] { log.ran.emplace_back(what); }; };
        std::vector<Findable> out{ { "A long text", "Test", "text.quote", "", open("text"), true }, { "A file", "Capture  1m", "photo", "", open("file") } };
        if (!query.empty()) std::erase_if(out, [&](const Findable & f) { return !lower(f.title).contains(query) && query != "hidden"; });
        return out;
    }
};
TestWindow::Make make_pane(TestPane::Log & log) {
    return [&log](TestWindow &) { return std::make_unique<TestPane>(log); };
}
}  // namespace

TEST("a page lives from the first visit to the end of the window") {
    TestPane::Log general, labs;
    {
        TestWindow w({ { Tab::general, make_pane(general) }, { Tab::labs, make_pane(labs) } });
        CHECK(general.made == 1 && general.shown == 1 && labs.made == 0);
        CHECK(w.stage.press("Labs") && w.view.tab() == Tab::labs && labs.made == 1 && labs.shown == 1 && general.hidden == 1);
        CHECK(w.stage.press("General") && general.made == 1 && general.shown == 2 && labs.hidden == 1 && labs.alive == 1);
        CHECK(w.stage.press("General") && general.shown == 2);
        w.stage.key(key::digits[8], mod::left_cmd);
        CHECK(w.view.tab() == Tab::labs);
        w.stage.key(key::comma, mod::right_cmd);
        CHECK(w.view.tab() == Tab::general);
        w.stage.key(key::digits[4], mod::left_cmd | mod::left_opt);
        CHECK(w.view.tab() == Tab::general && !w.closed);
        w.stage.key(key::w, mod::left_cmd);
        CHECK(w.closed);
    }
    CHECK(general.alive == 0 && labs.alive == 0 && general.hidden == 3);
}
TEST("a new visit starts at the top of the page") {
    TestPane::Log log;
    TestWindow    w({ { Tab::general, make_pane(log) }, { Tab::labs, make_pane(log) } });
    const float   top = w.stage.find("Row 1")->rect.y;
    w.stage.key(key::page_down);
    w.stage.advance(1);
    CHECK(!w.stage.find("Row 1"));
    w.stage.press("Labs");
    w.stage.press("General");
    CHECK(w.stage.find("Row 1") && w.stage.find("Row 1")->rect.y == top);
}
TEST("the quick find") {
    TestPane::Log general, labs;
    int           captures = 0;
    TestWindow    w({ { Tab::general, make_pane(general) }, { Tab::labs, make_pane(labs) } }, {}, [&](TestWindow & t) { t.actions.capture_area = [&] { ++captures; }; });
    const auto    rows = [&] {
        std::vector<std::string> out;
        for (const AxNode & n : w.stage.ui().nodes())
            if (n.role == "row") out.push_back(n.label);
        return out;
    };
    w.stage.key(key::k, mod::left_cmd);
    CHECK(rows() == std::vector<std::string>{ "General", "Appearance", "Vocabulary", "History", "Meetings", "Captures", "Modes" } && labs.alive == 1);
    w.stage.key(key::escape);
    CHECK(rows().empty() && labs.alive == 0 && !w.closed);

    // The best match is first. Return opens it.
    w.stage.press("Search settings");
    w.stage.type("lab");
    CHECK_EQ(rows().front(), "Labs");
    w.stage.key(key::enter);
    CHECK(w.view.tab() == Tab::labs && rows().empty());
    w.stage.key(key::k, mod::left_cmd);
    w.stage.type("microphone");
    CHECK(rows() == std::vector<std::string>{ "Row 25", "Row 25" });  // The two test pages have the same row.
    w.stage.key(key::down);
    w.stage.key(key::enter);
    CHECK(w.view.tab() == Tab::labs && labs.revealed == std::vector<std::string>{ "Row 25" });
    w.stage.advance(1);
    CHECK(w.stage.find("Row 25"));

    // Data and actions. Some of them do not need the page.
    w.stage.key(key::digits[1], mod::left_cmd);
    w.stage.key(key::k, mod::left_cmd);
    w.stage.type("screenshot area");
    w.stage.press("Capture Area Screenshot");
    CHECK(captures == 1 && rows().empty());
    w.stage.key(key::k, mod::left_cmd);
    w.stage.type("file");
    w.stage.press("A file");
    CHECK(general.ran == std::vector<std::string>{ "file" } && w.view.tab() == Tab::general);
    w.stage.key(key::k, mod::left_cmd);
    w.stage.type("hidden");
    CHECK_EQ(rows().size(), 4u);  // A match in a part of the text that the list does not show.
    w.stage.type("nothing has this");
    CHECK(rows().empty() && w.stage.find("Search settings"));
    w.stage.click({ 20, 640 });
    CHECK(!w.stage.find("nothing has this") && !w.closed);
    w.stage.key(key::k, mod::left_cmd);
    w.stage.type("switch light");
    w.stage.key(key::enter);
    CHECK(w.settings->appearance == Appearance::light);
}
TEST("the score of a match") {
    const Findable f{ .title = "Speech Model", .detail = "General", .keywords = "parakeet whisper" };
    CHECK(find_score(f, "") == 10 && find_score(f, " speech model ") == 100 && find_score(f, "spee") == 80 && find_score(f, "Model") == 55);
    CHECK(find_score(f, "whisper") == 30 && find_score(f, "model whisper") == 25 && find_score(f, "model x") == 0);
}
TEST("a new shortcut") {
    TestPane::Log    log;
    TestWindow       w({ { Tab::general, make_pane(log) } });
    ShortcutEditor & e = w.editor;
    std::vector<Slot> recorded;
    const auto       s = e.recorded.connect([&](Slot slot) { recorded.push_back(slot); });
    CHECK(e.text(Slot::dictation) == "Hold / 2x ⌥" && e.text(Slot::paste_last) == "Tap ⌥ ⇧ V" && e.text(Slot::cancel) == "Esc" && e.text(Slot::area) == "Not set");

    e.record(Slot::dictation);
    CHECK(e.recording() == Slot::dictation && e.note().empty());
    w.keys.hold(mod::left_cmd | mod::left_shift);
    CHECK_EQ(e.keys(), mod::left_cmd | mod::left_shift);
    w.keys.hold(0);
    CHECK(!e.recording() && w.settings->hotkey.text() == "cmd-shift-auto" && recorded == std::vector{ Slot::dictation });
    e.reset(Slot::dictation);
    CHECK(w.settings->hotkey == Binding::dictation() && e.note().empty());

    // The other shortcuts need a key.
    e.record(Slot::area);
    CHECK_EQ(e.note(), "Press a key shortcut for Capture area (Esc to cancel)");
    w.keys.hold(mod::left_opt);
    w.keys.hold(0);
    CHECK(e.note() == "Capture area requires a key (not a bare modifier)" && !w.settings->capture_area_hotkey);
    e.record(Slot::area);
    w.keys.press(key::digits[2], mod::left_cmd | mod::left_shift);
    CHECK(e.note() == "Capture area: Tap ⇧ ⌘ 2" && e.text(Slot::area) == "Tap ⇧ ⌘ 2");
    e.clear(Slot::area);
    CHECK(e.note() == "Cleared Capture area shortcut" && !w.settings->capture_area_hotkey);
    // Two features cannot have the same keys.
    e.record(Slot::area);
    w.keys.press(key::v, mod::left_opt | mod::left_shift);
    CHECK(e.note() == "Already used by Paste last" && !w.settings->capture_area_hotkey);
    e.record(Slot::cancel);
    w.keys.press(96);
    CHECK(w.settings->cancel_hotkey.text() == "custom:tap:F5" && !w.settings->cancel_hotkey.escape);
    e.record(Slot::cancel);
    w.keys.press(key::backspace);
    CHECK(w.settings->cancel_hotkey == CancelKey{} && e.note() == "Cancel dictation: Esc");
    e.clear(Slot::cancel);
    CHECK(!w.settings->cancel_hotkey.escape && !w.settings->cancel_hotkey.custom && e.text(Slot::cancel) == "Not set");
    e.record(Slot::paste_last);
    e.record(Slot::paste_last);
    CHECK(!e.recording() && e.note().empty());
}
TEST("extra shortcuts for the dictation") {
    TestPane::Log    log;
    TestWindow       w({ { Tab::general, make_pane(log) } });
    ShortcutEditor & e     = w.editor;
    const auto       extra = [&] { return *setting_text(*w.settings, "extra_dictation_hotkeys"); };
    const auto       lines = [&] { return shortcut_lines(*w.settings, "dictate"); };
    // A modifier alone is right here, and a new one is a hold or a double tap.
    e.record(extra_slot(0));
    CHECK_EQ(e.note(), "Press a key shortcut for Extra shortcut 1 (Esc to cancel)");
    w.keys.hold(mod::left_opt), w.keys.hold(0);
    CHECK(e.note() == "Already used by Primary shortcut" && extra().empty());
    e.record(extra_slot(0));
    w.keys.hold(mod::fn), w.keys.hold(0);
    e.record(extra_slot(1));
    w.keys.press(key::end, mod::fn);
    CHECK(e.note() == "Extra shortcut 2: Hold / 2x End" && extra() == "fn-auto custom:auto:End");
    // Other keys for a shortcut keep the way to press them.
    CHECK(w.settings.update([](Settings & s) { s.extra_dictation_hotkeys[1].press = Press::tap; }));
    e.record(extra_slot(1));
    w.keys.press(key::home, mod::fn);
    CHECK(e.text(extra_slot(1)) == "Tap Home" && lines().size() == 4 && lines()[2].title == "Dictate extra 1 (auto)" && lines()[2].keys == "Fn" && lines()[3].title == "Dictate extra 2 (tap)" &&
          lines()[3].slot == extra_slot(1));
    // ⌫ removes one. For a new one, it does nothing.
    e.record(extra_slot(0));
    w.keys.press(key::backspace);
    CHECK(e.note() == "Removed Extra shortcut 1" && extra() == "custom:tap:Home");
    e.record(extra_slot(1));
    w.keys.press(key::backspace);
    CHECK(e.note().empty() && extra() == "custom:tap:Home");
    e.clear(extra_slot(0));
    CHECK(e.note() == "Removed Extra shortcut 1" && extra().empty() && lines().size() == 2);
}
TEST("the window ignores the keys of a recording") {
    TestPane::Log log;
    TestWindow    w({ { Tab::general, make_pane(log) } });
    // The event tap reports ⌘W first, and the window gets the same key later.
    w.editor.record(Slot::area);
    w.keys.press(key::w, mod::left_cmd);
    w.now += 299ms;
    w.stage.key(key::w, mod::left_cmd);
    CHECK(w.settings->capture_area_hotkey && !w.closed);
    w.editor.record(Slot::area);
    w.stage.key(key::w, mod::left_cmd);
    CHECK(w.editor.recording() && !w.closed);
    w.editor.stop();
    // Without a permission for the event tap, the window reports its keys.
    w.keys.access = KeySource::Access::none;
    w.editor.record(Slot::window);
    w.stage.send({ .kind = Event::Kind::modifiers, .mods = mod::left_opt });
    CHECK_EQ(w.editor.keys(), mod::left_opt);
    w.stage.key(key::d, mod::left_opt);
    CHECK_EQ(w.editor.text(Slot::window), "Tap ⌥ D");
}
TEST("the sheet of shortcuts") {
    TestPane::Log log;
    TestWindow    w({ { Tab::general, make_pane(log) } });
    CHECK_EQ(shortcut_lines(*w.settings, "").size(), 5u + 10 + 13 + 9 + 4 + 6);
    const auto titles = [&](std::string_view filter) { return shortcut_lines(*w.settings, filter) | std::views::transform(&ShortcutLine::title) | std::ranges::to<std::vector>(); };
    CHECK(titles("quit") == std::vector<std::string>{ "Global", "Quit Cex" } && titles("meetings").size() == 7 && titles("not set").size() == 7 && titles("xyz").empty());

    w.stage.key(key::slash, mod::left_cmd | mod::left_shift);
    CHECK(w.stage.press("Capture area screenshot") && w.editor.recording() == Slot::area);
    w.keys.press(key::digits[4], mod::left_cmd | mod::left_opt);
    CHECK(!w.editor.recording() && w.stage.find("Capture area screenshot") && w.settings->capture_area_hotkey);
    // The first Escape clears the filter, and the second one closes the sheet.
    w.now += 300ms;
    w.stage.type("quit");
    CHECK(!w.stage.find("Capture area screenshot") && w.stage.find("Quit Cex"));
    w.stage.key(key::escape);
    CHECK(w.stage.find("Capture area screenshot"));
    w.stage.key(key::escape);
    CHECK(!w.stage.find("Capture area screenshot") && !w.closed);
    w.stage.key(key::escape);
    CHECK(w.closed);
}
TEST("a note of the app") {
    TestPane::Log log;
    std::string   opened;
    TestWindow    w({ { Tab::general, make_pane(log) } }, {}, [&](TestWindow & t) { t.actions.open_url = [&](std::string_view url) { opened = url; }; });
    const auto    shows = [&](std::string_view note) { return w.stage.find(note) != nullptr; };
    w.stage.advance(1);
    CHECK(!w.stage.ui().next_frame());  // Without a note, no frame waits.

    w.view.say("Copied capture to clipboard");
    w.stage.advance(1);
    CHECK(shows("Copied capture to clipboard") && w.stage.ui().next_frame() > 2s);
    w.picture("note");
    // The next one replaces it, and has its own 4 seconds.
    w.view.say("Moved capture to Trash");
    w.stage.advance(3.5);
    CHECK(shows("Moved capture to Trash") && !shows("Copied capture to clipboard"));
    // A click goes to the row behind it.
    const Point middle = w.stage.find("Moved capture to Trash")->rect.center();
    CHECK_EQ(w.stage.find("Row 1")->value, "0");
    w.stage.click(middle);
    CHECK_EQ(w.stage.find("Row 1")->value, "1");
    w.stage.advance(1);
    CHECK(!shows("Moved capture to Trash") && !w.stage.ui().next_frame());
    w.view.say("");
    w.stage.advance(0.1);
    CHECK(!w.stage.ui().next_frame());

    // The note rises to its place, but not with reduced motion.
    const auto start_y = [&](bool still) {
        w.view.still = still;
        w.view.say("Copied");
        w.stage.advance(0.02);
        const float y = w.stage.find("Copied")->rect.y;
        w.stage.advance(1);
        const float end = w.stage.find("Copied")->rect.y;
        w.stage.advance(4);
        return y - end;
    };
    CHECK(start_y(false) > 4 && start_y(true) == 0);

    CHECK(w.stage.press("Based on Hex 4") && opened == "https://github.com/anomalyco/hex");
}
TEST("the title bar has light in the Holy theme") {
    const Rect  page   = page_area({ size::window_w, size::window_h });
    const float middle = std::round(page.center().x);
    for (const bool dark : { true, false })
        for (const Skin skin : { Skin::holy, Skin::standard }) {
            const Theme   theme = make_theme(dark, skin);
            TestPane::Log log;
            TestWindow    w({ { Tab::general, make_pane(log) } }, { .dark = dark, .skin = skin });
            const auto    pixels = w.stage.pixels();
            const auto    gold   = [](int red, int blue) { return red - blue; };
            const auto    at     = [&](float x, float y) {
                const uint32_t p = pixels[size_t(y * 2) * size_t(size::window_w * 2) + size_t(x * 2)];
                return gold(int(p & 255), int(p >> 16 & 255));
            };
            const auto flat = [&](Color c) { return gold(int(std::lround(c.r * 255)), int(std::lround(c.b * 255))); };
            CHECK((at(middle, page.y + 3) > flat(theme.page) + 20) == (skin == Skin::holy));
            CHECK(std::abs(at(middle, page.y + size::header - 2) - flat(theme.page)) <= 2);  // It ends before the line below the title.
            // Around the page, there is only the color of the window.
            for (const auto & [x, y] : { std::pair(middle, page.y - 2), { page.x + 200, page.y - 2 }, { page.right() + 2, page.y + 60 }, { middle, page.bottom() + 2 } })
                CHECK(std::abs(at(x, y) - flat(theme.window)) <= 1);
        }
}
TEST("a closed window") {
    TempFolder     dir;
    SettingsStore  settings{ dir / "settings.json" };
    FakeKeys       keys;
    FakeDictation  dictation;
    Shortcuts      shortcuts{ keys, dictation };
    ShortcutEditor editor{ settings, shortcuts };
    MainWindow     window{ settings, editor, {} };
    window.say("Copied capture to clipboard");
    window.refresh();
    window.close();
    CHECK(!window.tab());
    Stage stage([view = window.view()](Ui & ui) { view->draw(ui); }, { size::window_w, size::window_h }, make_theme(true));
    CHECK(!stage.find("Copied capture to clipboard"));
}
TEST("an event in a sheet draws only the sheet again") {
    TestPane::Log log;
    TestWindow    w({ { Tab::general, make_pane(log) }, { Tab::labs, make_pane(log) } });
    Stage &       s = w.stage;
    // The same pixels as in a frame that draws everything. A movement of the pointer makes such a frame.
    const auto complete = [&] {
        const auto pixels = s.pixels();
        s.pointer(s.ui().pointer());
        return pixels == s.pixels();
    };
    const auto partly = [&] { return s.ui().event_area_is_all() && complete(); };
    const Event wheel{ .kind = Event::Kind::scroll, .at = { 440, 300 }, .scroll = { 0, -30 } };
    s.key(key::k, mod::left_cmd);
    CHECK(complete());
    s.key(key::down);
    CHECK(partly());
    s.send(wheel);
    CHECK(partly());
    s.type("e");
    CHECK(partly());
    s.type("labs");  // Fewer rows, so the sheet is smaller.
    CHECK(!s.ui().event_area_is_all() && complete());
    s.key(key::slash, mod::left_cmd);
    CHECK(complete());
    s.send(wheel);
    CHECK(partly());
    s.type("quit");
    CHECK(partly());
    s.type("nothing");
    CHECK(partly());
    s.key(key::escape);
    CHECK(partly());
    s.key(key::escape);
    CHECK(!s.ui().event_area_is_all() && complete());
}
TEST("dropped audio files") {
    std::vector<std::string> files;
    TestPane::Log            log;
    TestWindow               w({ { Tab::general, make_pane(log) } }, {}, [&](TestWindow & t) { t.actions.transcribe = [&](std::vector<std::string> f) { files = std::move(f); }; });
    w.stage.send({ .kind = Event::Kind::move, .at = { 400, 300 }, .files = { "drag" } });
    w.picture("drop");
    w.stage.send({ .kind = Event::Kind::drop, .at = { 400, 300 }, .files = { "/a/One.WAV", "/a/two.txt" } });
    CHECK(files == std::vector<std::string>{ "/a/One.WAV", "/a/two.txt" });  // The transcriber checks the types.
}

}  // namespace cex
