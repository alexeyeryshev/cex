// The main window without a screen, for the tests of its pages:
//
//     TestWindow w({ { Tab::labs, [](TestWindow & w) { return std::make_unique<LabsPane>(w.settings); } } });
//     CHECK(w.stage.press("Copy only") && w.settings->copy_only);
//     w.picture("labs");                    // Writes $CEX_PICTURES/labs.png, if the variable has a value.
#pragma once
#include "check.hpp"
#include "window/main_window.hpp"

#include "base/paths.hpp"

namespace cex {

struct FakeKeys final : KeySource {
    Access                     access = Access::full;
    Fn<void(const KeyEvent &)> on_event;
    Access                     start(Fn<void(const KeyEvent &)> f) override { return on_event = std::move(f), access; }
    void                       set_filter(const KeyFilter &) override {}
    [[nodiscard]] uint64_t     activity() const override { return 0; }
    [[nodiscard]] bool         all_keys_up() const override { return true; }
    void                       break_chord(Mods) override {}
    bool                       switch_caps_lock_off() override { return true; }
    // The user presses keys. The event tap reports them.
    void hold(Mods mods) { on_event({ .kind = KeyEvent::Kind::modifiers, .mods = mods, .time = Clock::now() }); }
    void press(KeyCode key, Mods mods = 0) { on_event({ .kind = KeyEvent::Kind::down, .key = key, .mods = mods, .time = Clock::now() }); }
};
struct FakeDictation final : DictationControl {
    [[nodiscard]] Take take() const override { return {}; }
    void               start(bool, Time) override { ++starts; }
    void               stop(Time) override {}
    void               cancel() override {}
    void               ask_to_cancel() override {}
    void               keep_recording() override {}
    void               typed() override {}
    void               clicked(Fn<void()>) override {}
    int                starts = 0;
};

struct TestLook {
    bool     dark = true;
    Skin     skin = Skin::standard;
    ui::Size size{ ui::size::window_w, ui::size::window_h };
};
struct TestWindow : NoCopy {
    using Make = std::function<std::unique_ptr<Pane>(TestWindow &)>;

    TempFolder     dir;
    SettingsStore  settings{ dir / "settings.json" };
    FakeKeys       keys;
    FakeDictation  dictation;
    Shortcuts      shortcuts{ keys, dictation };
    Clock::time_point now{ 1h };  // Of the shortcut editor. It stands still, so a busy computer does not change a test.
    ShortcutEditor editor{ settings, shortcuts, [this] { return now; } };
    MainActions    actions{ .version = "0.1.0" };
    Pages          pages;
    MainView       view{ settings, editor, actions, pages };
    Tab            first;
    bool           opened = false, closed = false;
    ui::Stage      stage;

    // The window opens the first page. `before` can change the settings first.
    TestWindow(std::vector<std::pair<Tab, Make>> make, const TestLook & look = {}, const std::function<void(TestWindow &)> & before = {})
        : first(make.empty() ? Tab::general : make[0].first), stage(start(std::move(make), before), look.size, ui::make_theme(look.dark, look.skin)) {
        view.close = [this] { closed = true; };
    }

    // The state of the app changed, so the window shows it.
    void refresh() { view.refresh(), stage.advance(0.01); }
    void picture(std::string_view name) {
        if (const auto folder = environment("CEX_PICTURES"); !folder.empty()) CHECK(stage.save_png(std::format("{}/{}.png", folder, name)));
    }

  private:
    ui::View start(std::vector<std::pair<Tab, Make>> make, const std::function<void(TestWindow &)> & before) {
        shortcuts.start();
        if (before) before(*this);
        for (auto & [tab, f] : make) pages[static_cast<size_t>(tab)] = [this, make_one = std::move(f)] { return make_one(*this); };
        return [this](ui::Ui & ui) {
            if (!std::exchange(opened, true)) view.open(ui, first);
            view.draw(ui);
            // The buttons of the window, as in the pictures of Hex 4.
            for (const auto & [x, color] : { std::pair(26.f, 0xff5f57u), { 49.f, 0xfebc2eu }, { 72.f, 0x28c840u } }) ui.canvas().fill({ x - 7, 19, 14, 14 }, ui::rgb(color), 7);
        };
    }
};

}  // namespace cex
