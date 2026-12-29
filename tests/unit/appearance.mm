#include "appearance/appearance.hpp"

#include "fake_hud.hpp"
#include "main_window.hpp"

#import <AppKit/AppKit.h>
#include <set>

namespace cex {
using namespace ui;

namespace {

constexpr auto kStreams = "parakeet-unified-en-0.6b-Q8_0.gguf", kWaits = "cohere-transcribe-2.0-Q8_0.gguf";

// The Appearance page in a window, with files that look like models.
struct Page {
    std::unique_ptr<Models>                 models;
    FakeHud *                               host = new FakeHud;
    std::unique_ptr<Hud>                    hud;
    std::function<void(const AudioBlock &)> microphone;
    int                                     listeners = 0, drawn = 0;
    TestWindow                              w;

    explicit Page(const std::function<void(Settings &)> & change = [](Settings &) {}, const TestLook & look = { .size = { 880, 1300 } }, std::initializer_list<std::string_view> files = { kStreams })
        : w({ { Tab::appearance, [this](TestWindow & t) { return std::make_unique<AppearancePane>(t.settings, *models, *hud, [this](auto f) { return listen(std::move(f)); }); } } }, look, [&](TestWindow & t) {
              (void) t.settings.update(change);
              (void) make_folders(t.dir / "models");
              for (const auto f : files) install(t, f);
              models = std::make_unique<Models>(t.settings, Models::Places{ .own = t.dir / "models", .hex = t.dir / "hex", .offers = {}, .loopback = true });
              hud    = std::make_unique<Hud>(t.settings, [] { return true; }, std::unique_ptr<hud::Host>(host));
          }) {
        w.view.redraw = [this] { ++drawn; };
    }
    ~Page() { w.view.open(w.stage.ui(), Tab::general); }  // The page ends before the HUD.

    static void install(TestWindow & t, std::string_view file) { (void) write_file(std::format("{}/models/{}", t.dir.path, file), std::string(1'100'000, 'x')); }
    std::shared_ptr<void> listen(std::function<void(const AudioBlock &)> f) {
        ++listeners, microphone = std::move(f);
        return std::shared_ptr<void>(nullptr, [this](void *) { --listeners, microphone = nullptr; });
    }

    const Settings & settings() { return *w.settings; }
    bool             press(std::string_view label) { return w.stage.send({}), w.stage.press(label); }
    bool             on(std::string_view label) { return w.stage.find(label) && w.stage.find(label)->value == "1"; }
    bool             shows(std::string_view label) { return w.stage.find(label) != nullptr; }
    void             key(KeyCode k) { w.stage.key(k); }
    bool             load() { return run_until([this] { return drawn > 0; }); }  // The shaders and the small icons.
    // The colors of a part of the window.
    std::vector<uint32_t> pixels(Rect r) {
        const auto            all = w.stage.pixels();
        std::vector<uint32_t> out;
        for (int y = int(r.y * 2); y < int(r.bottom() * 2); ++y)
            for (int x = int(r.x * 2); x < int(r.right() * 2); ++x) out.push_back(all[size_t(y) * size_t(w.stage.ui().size().w * 2) + size_t(x)]);
        return out;
    }
};
constexpr Rect kStage{ 216, 76, 636, 128 };

void waveform(Settings & s) { s.live_preview = false; }

}  // namespace

// --- Live Words ---------------------------------------------------------------------------------------------------

TEST("Live Words need a model that streams") {
    struct Case {
        std::initializer_list<std::string_view> files;
        std::string_view                        language;
        bool                                    streams;
        std::string_view                        note;
    };
    constexpr std::string_view kInstall = "Live Words requires Parakeet 0.6B (English) installed. Showing the waveform for now.";
    for (const Case & c : {
             Case{ {}, "", false, kInstall },
             { { kStreams }, "", true, "" },
             { { kWaits }, "", false, kInstall },
             { { kWaits }, "en", false, kInstall },
             { { kWaits }, "de", false, "Live Words is unavailable for non-English with this model. Showing the waveform." },
             { { kWaits, kStreams }, "en", true, "" },
             { { kWaits, kStreams }, "de", false, "Live Words is unavailable for non-English with this model. Showing the waveform." },
         }) {
        const TempFolder dir;
        SettingsStore    settings(dir / "settings.json");
        (void) make_folders(dir / "own");
        for (const auto f : c.files) (void) write_file(std::format("{}/own/{}", dir.path, f), std::string(1'100'000, 'x'));
        (void) settings.update([&](Settings & s) { s.model_lang = c.language, s.model_path = c.files.size() ? std::format("{}/own/{}", dir.path, *c.files.begin()) : ""; });
        const Models models(settings, { .own = dir / "own", .hex = dir / "hex", .offers = {}, .loopback = true });
        CHECK_EQ(can_stream(models, *settings), c.streams);
        CHECK_EQ(live_words_note(models, *settings), c.note);
    }
}

// --- The settings ---------------------------------------------------------------------------------------------------

TEST("each choice changes its setting") {
    Page p;
    CHECK(p.on("Style: Live Words") && p.on("Rim: Grail") && !p.shows("Motion: Zip") && !p.shows("Silk Braid"));
    CHECK(p.press("Rim: Sanguine") && p.settings().live_words_rim == Rim::sanguine);
    CHECK(p.press("Rim: Pearl") && p.settings().live_words_rim == Rim::pearl);
    CHECK(p.press("Rim: Prism") && p.settings().live_words_rim == Rim::prism);
    CHECK(p.press("Position: Notch") && p.settings().anchor == HudAnchor::notch);
    CHECK(p.press("Position: Bottom") && p.settings().anchor == HudAnchor::bottom);

    CHECK(p.press("Style: Waveform") && p.settings().live_preview == false && p.settings().hud_visible);
    CHECK(p.on("Style: Waveform") && p.on("Pill height: 28") && p.on("Hex Pearl") && !p.shows("Rim: Pearl"));
    CHECK(p.press("Pill height: 30") && p.settings().hud_height == 30);
    CHECK(p.press("Pill height: 26") && p.settings().hud_height == 26);
    CHECK(p.press("Motion: Zip") && p.settings().hud_motion == HudMotion::glass_melt);
    CHECK(p.press("Motion: Quiet") && p.settings().hud_motion == HudMotion::quiet);
    CHECK(p.press("Motion: Caustic") && p.settings().hud_motion == HudMotion::glass_sonar);
    CHECK(p.press("Silk Braid") && p.settings().scope == Scope::silk_braid);
    CHECK(p.press("Horizon Line") && p.settings().scope == Scope::horizon_line && p.on("Horizon Line") && !p.on("Hex Pearl"));

    // The style stays in the settings while the HUD is off.
    CHECK(p.press("Style: Off") && !p.settings().hud_visible && p.settings().live_preview == false);
    CHECK(!p.shows("Position: Auto") && !p.shows("Hex Pearl") && p.shows("Theme: Blood"));
    CHECK(p.press("Style: Live Words") && p.settings().hud_visible && p.settings().live_preview == true);

    CHECK(p.on("Theme: Holy") && p.press("Theme: Blood") && p.settings().theme == Skin::blood);
    CHECK(p.press("Theme: Standard") && p.settings().theme == Skin::standard);
    CHECK(p.press("Theme: Holy") && p.settings().theme == Skin::holy);
    CHECK(p.press("Color mode: Light") && p.settings().appearance == Appearance::light);
    CHECK(p.press("Color mode: System") && p.settings().appearance == Appearance::system);
}
TEST("the page shows a look that only the command line offers as the closest choice") {
    Page a([](Settings & s) { s.live_words_rim = Rim::split; }), g([](Settings & s) { s.live_words_rim = Rim::garnet; });
    CHECK(a.on("Rim: Prism") && g.on("Rim: Sanguine"));
    Page b([](Settings & s) { waveform(s), s.scope = Scope::ghost_matrix, s.hud_motion = HudMotion::comet; });
    CHECK(b.on("Motion: Caustic") && !b.on("Hex Pearl") && !b.on("Silk Braid"));
}
TEST("without a choice, the style depends on the model") {
    CHECK(Page().on("Style: Live Words"));
    Page p([](Settings &) {}, { .size = { 880, 1300 } }, { kWaits });
    CHECK(p.on("Style: Waveform"));
    // The download of a model that streams ends.
    p.install(p.w, kStreams);
    p.drawn = 0;
    p.models->refresh();
    CHECK_EQ(p.drawn, 1);
    p.w.stage.send({});
    CHECK(p.on("Style: Live Words"));
}
TEST("the page tells why it cannot save a setting") {
    Page       p;
    const auto file = p.w.dir / "settings.json";
    const Rect tray = p.w.stage.find("Classic")->rect, note{ 216, tray.center().y + 40, 636, 20 };
    const auto empty = p.pixels(note);
    (void) remove_file(file);
    (void) make_folders(file + "/folder");  // Nobody can write a file with the name of a folder.
    p.press("Position: Top");
    CHECK(p.pixels(note) != empty);
    (void) remove_tree(file);
    p.press("Position: Notch");
    CHECK(p.pixels(note) == empty && p.settings().anchor == HudAnchor::notch);
}

// --- The preview ----------------------------------------------------------------------------------------------------

TEST("the preview button, Return, and Space start and stop the HUD") {
    Page p(waveform);
    CHECK(p.press("Preview") && p.hud->previews() && p.host->shown == 1 && p.shows("Stop"));
    CHECK(p.press("Stop") && !p.hud->previews() && p.shows("Preview"));
    p.key(key::enter);
    CHECK(p.hud->previews());
    p.key(key::space);
    CHECK(!p.hud->previews());

    // The preview starts again after a change, and it shows the state of the stage.
    p.press("Preview");
    const int before = p.host->placed;
    CHECK(p.press("Position: Top") && p.hud->previews() && p.host->placed > before);
    CHECK(p.press("Processing") && p.on("Processing") && p.hud->previews());
    // The page draws again after the end of a preview.
    p.drawn = 0;
    p.hud->show({ .phase = DictationStatus::Phase::listening });
    CHECK(!p.hud->previews() && p.drawn == 1);
}

// --- The pill on the stage ------------------------------------------------------------------------------------------

TEST("the pill moves on the stage only while the user sees it") {
    Page p([](Settings &) {}, {});
    CHECK(p.w.stage.ui().next_frame() == 16ms);
    CHECK_EQ(p.w.stage.ui().next_area().w, kStage.w);
    CHECK(p.load());
    p.w.stage.send({});
    const auto first = p.pixels(kStage);
    p.w.stage.advance(0.5);
    CHECK(p.pixels(kStage) != first);
    CHECK(std::ranges::count_if(first, [](uint32_t c) { return (c & 0xff) > 200; }) > 100);  // Letters and the red rim.

    // The stage is above the visible part after a jump to the end.
    p.key(key::end);
    p.w.stage.advance(5);
    CHECK(!p.w.stage.ui().next_frame());
    p.key(key::home);
    p.w.stage.advance(2);
    CHECK(p.w.stage.ui().next_frame().has_value());
    p.press("Style: Off");
    p.w.stage.advance(2);
    CHECK(!p.w.stage.ui().next_frame());
}
TEST("the pill rests while another window is active") {
    for (const bool words : { true, false }) {
        Page       p([&](Settings & s) { s.live_preview = words; });
        Ui         ui;
        Canvas     none(nullptr, {}, 1);
        double     time = 100;
        const auto next = [&](bool active) {
            time += 0.1;
            for (const auto pass : { Ui::Pass::layout, Ui::Pass::draw }) ui.run(pass, [&](Ui & u) { p.w.view.draw(u); }, { { 880, 1300 }, make_theme(true), time, active }, none);
            return ui.next_frame();
        };
        CHECK(next(true).has_value());
        CHECK(!next(false) && !next(false));
        CHECK(next(true).has_value());
    }
}
TEST("the stage and the small pills take turns on a fast display") {
    Page       p(waveform);
    Canvas     none(nullptr, {}, 1);
    const auto heights = [&](double rate) {  // Of the areas that the next frames draw.
        Ui              ui;
        std::set<float> out;
        for (int i = 0; i < 20; ++i) {
            for (const auto pass : { Ui::Pass::layout, Ui::Pass::draw }) ui.run(pass, [&](Ui & u) { p.w.view.draw(u); }, { { 880, 1300 }, make_theme(true), 100 + i / rate, true }, none);
            if (i > 1) out.insert(ui.next_area().h);
            CHECK(ui.next_frame() == 8ms);
        }
        return out;
    };
    CHECK((heights(120) == std::set{ 152.f, 162.f }));
    CHECK((heights(60) == std::set{ 514.f }));  // Both in each frame.
}
TEST("a click on the selected motion shows it again") {
    Page p(waveform);
    CHECK(p.load());
    // The dots of the pill, also the weak ones.
    const auto dots = [&] {
        const auto all = p.pixels({ 480, 118, 108, 28 });
        return std::ranges::count_if(all, [](uint32_t c) { return (c & 0xff) > 60; });
    };
    p.w.stage.advance(0.5);
    const auto before = dots();
    CHECK(p.press("Motion: Caustic"));
    p.w.stage.advance(0.25);
    CHECK_EQ(dots(), 0);  // It left,
    p.w.stage.advance(1);
    CHECK(dots() > before / 2);  // and it is here again.
    // So does a click on another motion.
    CHECK(p.press("Motion: Zip"));
    p.w.stage.advance(0.25);
    CHECK_EQ(dots(), 0);
}
TEST("the small pills keep their right end in the row") {
    Page p(waveform);
    CHECK(p.load());
    const Rect row = p.w.stage.find("Silk Braid")->rect, end{ row.right() - 24, row.center().y - 1, 6, 2 };
    for (const char * state : { "Listening", "Processing" }) {
        p.press(state);
        p.w.stage.advance(1.5);
        const auto card = p.pixels({ row.center().x, row.center().y - 1, 6, 2 }), pill = p.pixels(end);
        CHECK(std::ranges::none_of(pill, [&](uint32_t c) { return c == card[0]; }));
    }
}
TEST("the page listens only if the microphone is open all the time") {
    CHECK_EQ(Page([](Settings & s) { s.keep_mic_open = false; }).listeners, 0);
    Page p([](Settings & s) { waveform(s), s.keep_mic_open = true; });
    CHECK_EQ(p.listeners, 1);
    CHECK(p.load());
    // The wave is higher while the user speaks.
    const auto height = [&](float rms) {
        const std::vector<float> pcm(320, rms);
        for (int i = 0; i < 90; ++i) p.microphone({ .pcm = pcm, .rms = rms }), p.w.stage.advance(0.01);
        const auto all = p.pixels({ 480, 118, 108, 9 });
        return std::ranges::count_if(all, [](uint32_t c) { return (c & 0xff) > 120; });
    };
    const auto quiet = height(0.0001f);
    CHECK(height(0.2f) > quiet + 50);
    p.w.view.open(p.w.stage.ui(), Tab::labs);
    CHECK_EQ(p.listeners, 0);
}

// --- The icon of the app --------------------------------------------------------------------------------------------

TEST("the icons go around in a circle") {
    Page p([](Settings &) {}, { .size = { 880, 1300 } });
    CHECK(p.on("Grail"));
    for (const auto icon : { AppIcon::ruby, AppIcon::garnet, AppIcon::capillary, AppIcon::eclipse, AppIcon::classic, AppIcon::grail }) CHECK(p.press("Next icon") && p.settings().app_icon == icon);
    CHECK(p.press("Previous icon") && p.settings().app_icon == AppIcon::classic);
    p.key(key::right);
    CHECK(p.settings().app_icon == AppIcon::grail);
    p.key(key::left);
    CHECK(p.settings().app_icon == AppIcon::classic);
    CHECK(p.press("Eclipse") && p.settings().app_icon == AppIcon::eclipse && p.on("Eclipse") && !p.on("Classic"));
}
TEST("the large icon turns to the pointer") {
    Page p([](Settings &) {}, { .size = { 880, 1300 } });
    CHECK(p.load());
    const Rect at = p.w.stage.find("Next icon")->rect, icon{ 460, at.y - 40, 148, 130 };
    p.w.stage.send({});
    const auto flat = p.pixels(icon);
    p.w.stage.pointer({ icon.x + 10, icon.y + 10 });
    p.w.stage.advance(1);
    const auto turned = p.pixels(icon);
    CHECK(turned != flat);
    p.w.stage.pointer({ 20, 20 });
    p.w.stage.advance(2);
    CHECK(p.pixels(icon) == flat);
}
TEST("the quick find shows the icon at the bottom of the page") {
    Page p([](Settings &) {}, {});
    CHECK(!p.shows("Classic"));
    p.w.view.open(p.w.stage.ui(), Tab::appearance, "App Icon");
    p.w.stage.advance(3);
    CHECK(p.shows("Classic"));
}
TEST("the Dock shows the icon of the settings") {
    [NSApplication sharedApplication];
    const auto pixels = [] { return NSApp.applicationIconImage.TIFFRepresentation; };
    NSData * const own = pixels();
    show_in_dock(AppIcon::garnet, false);
    NSData * const garnet = pixels();
    CHECK(NSApp.applicationIconImage.size.width == 128 && ![garnet isEqualToData:own]);
    show_in_dock(AppIcon::grail, false);  // The bundle has this one.
    CHECK([pixels() isEqualToData:own]);
    show_in_dock(AppIcon::grail, true);
    CHECK(NSApp.applicationIconImage.size.width == 128 && ![pixels() isEqualToData:own] && ![pixels() isEqualToData:garnet]);

    // The Dock runs since the login. A new copy of the app is younger, and the programs of macOS are older.
    const TempFolder folder;
    CHECK(write_file(folder / "cex-app", "new"));
    CHECK(dock_can_be_wrong(folder / "cex-app") && dock_can_be_wrong("/no/app") && !dock_can_be_wrong("/bin/ls"));
}

TEST("pictures of the Appearance page") {
    struct Look {
        std::string_view name;
        bool             dark;
        Skin             skin;
        bool             waves = false;
    };
    for (const Look & l : { Look{ "appearance", true, Skin::holy }, { "appearance-light", false, Skin::holy }, { "appearance-standard", true, Skin::standard }, { "appearance-blood", true, Skin::blood }, { "appearance-waveform", true, Skin::holy, true } }) {
        Page p([&](Settings & s) { s.live_preview = !l.waves, s.appearance = l.dark ? Appearance::dark : Appearance::light, s.theme = l.skin; }, { l.dark, l.skin });
        CHECK(p.load());
        p.w.stage.advance(2);
        p.w.picture(l.name);
        p.key(key::end);
        p.w.stage.advance(2);
        p.w.picture(std::format("{}-end", l.name));
    }
}

}  // namespace cex
