#include "general/general.hpp"
#include "main_window.hpp"

#include "media/media.hpp"
#include "system/clipboard.hpp"

#include <set>

namespace cex {
using namespace ui;

namespace {

// The page with everything that it needs. The start is the state in the pictures of Hex 4.
struct GeneralTest {
    std::set<Permission>              missing;
    ControlList                       control;
    std::optional<AppInfo>            hex;
    std::vector<int>                  quits;
    std::vector<Permission>           asked;
    Speech::State                     speech        = Speech::State::ready;
    bool                              cleanup_ready = true, can_import = false;
    std::atomic<bool>                 at_login = false, refuses = false;  // macOS does not start the app at login.
    Inputs                            inputs{ { { "builtin-mic", "MacBook Pro Microphone" }, { "display-mic", "Studio Display Microphone" }, { "usb-mic", "USB Podcast Mic" } }, "builtin-mic" };
    std::function<void(float)>        level;
    std::vector<Sound>                sounds;
    UpdateLabels                      update;
    int                               updates = 0, setups = 0;
    std::shared_ptr<int>              watch = std::make_shared<int>();
    std::function<void(std::string)>  import;
    std::string                       in_memory;  // The path of a model.
    std::vector<std::string>          trashed;
    bool                              no_trash = false;

    std::unique_ptr<Models> models;
    TestWindow              w;

    using Before = std::function<void(GeneralTest &, TestWindow &)>;
    explicit GeneralTest(const TestLook & look = {}, std::vector<const char *> files = { "parakeet-unified-en-0.6b-Q8_0.gguf", "Qwen3-ASR-1.7B-Q8_0.gguf", "cohere-transcribe-2.0-Q8_0.gguf" },
                         const Before & before = {})
        : w({ { Tab::general, [this](TestWindow & t) { return std::make_unique<GeneralPane>(t.settings, *models, t.editor, actions()); } } }, look, [&](TestWindow & t) {
              const std::string folder = t.dir / "models";
              CHECK(make_folders(folder + "/cleanup-v3").has_value() && make_folders(t.dir / "hex").has_value());
              if (before) before(*this, t);
              for (const char * file : files) CHECK(write_file(folder + "/" + file, std::string(1'100'000, 'x')).has_value());
              if (!files.empty()) CHECK(write_file(folder + "/cleanup-v3/runtime.json", "{}").has_value());
              models = std::make_unique<Models>(t.settings, Models::Places{ .own = folder, .hex = t.dir / "hex", .offers = {}, .loopback = true });
          }) {
        ::setenv("CEX_CLIPBOARD", "local.cex.test.general", 1);
    }
    GeneralActions actions() {
        return {
            .granted             = [this](Permission p) { return !missing.contains(p); },
            .allow               = [this](Permission p) { asked.push_back(p); },
            .watch               = [this] { return watch; },
            .control             = control,
            .hex                 = [this] { return hex; },
            .quit                = [this](int pid) { quits.push_back(pid), hex.reset(); },
            .speech              = [this] { return speech; },
            .uses_model          = [this](const std::string & path) { return path == in_memory; },
            .trash               = [this](const std::string & path) -> Result<> { return no_trash ? fail("no") : (trashed.push_back(path), remove_tree(path)); },
            .cleanup_ready       = [this] { return cleanup_ready; },
            .microphones         = [this] { return inputs; },
            .listen              = [this](std::function<void(float)> f) { return level = std::move(f), std::make_shared<int>(); },
            .preview             = [this](Sound s) { sounds.push_back(s); },
            .starts_at_login     = [this] { return at_login.load(); },
            .set_starts_at_login = [this](bool on) -> Result<> {
                if (refuses || is_main_thread()) return fail("macOS says no");
                at_login = on;
                return {};
            },
            .update              = [this] { return update; },
            .press_update        = [this] { ++updates; },
            .run_setup           = [this] { ++setups; },
            .can_import          = [this] { return can_import; },
            .import_hex          = [this](auto done) { import = std::move(done); },
        };
    }
    const Settings & s() const { return *w.settings; }
};
constexpr TestLook kTall{ .size = { 880, 2600 } };

std::string labels(const Binding & b) {
    std::string out;
    for (const StageKey & k : stage_keys(b)) std::format_to(std::back_inserter(out), "{}{}{}", out.empty() ? "" : " ", k.side, k.label);
    return out;
}

}  // namespace

TEST("the stage shows the keys of a shortcut in the order of Apple") {
    CHECK_EQ(labels({ .shift = Side::any, .cmd = Side::any }), "⌘ ⇧");
    CHECK_EQ(labels({ .opt = Side::right }), "Right⌥");
    CHECK_EQ(labels({ .opt = Side::both }), "Left⌥ Right⌥");
    CHECK_EQ(labels({ .ctrl = Side::any, .opt = Side::any, .key = key::k }), "⌃ ⌥ K");
    CHECK_EQ(labels({ .ctrl = Side::any, .opt = Side::any, .shift = Side::any, .cmd = Side::any, .fn = true, .key = key::space }), "fn ⌃ ⌥ ⇧ ⌘ Space");
    CHECK_EQ(stage_keys({ .fn = true })[0].symbol, "globe");
    CHECK(stage_keys({}).empty());

    const Rect row{ 216, 262, 636, 54 };
    const auto keys = stage_keys({ .ctrl = Side::any, .opt = Side::any, .key = key::k });
    const auto all  = stage_keys({ .ctrl = Side::both, .opt = Side::both, .shift = Side::both, .cmd = Side::both, .fn = true, .key = key::space });
    const auto at = stage_places(keys, row, 16), small = stage_places(all, row, 44);
    CHECK(at[0].w == 32.5f && at[0].h == 30 && at[2].right() == row.right() - 16 && at[1].x > at[0].right());
    CHECK(at[0].center().y == row.center().y);
    CHECK(small.size() == 10 && small[0].h < 30 && small[0].x > row.center().x - 24 && small.back().right() <= row.right() - 43);
}

TEST("record a shortcut on the General page") {
    GeneralTest t;
    const auto  detail = [&] { return t.w.stage.find("Dictation shortcut")->value; };
    CHECK_EQ(detail(), "Hold / 2x ⌥");
    CHECK(!t.w.stage.find("Reset shortcut"));
    t.w.stage.press("Dictation shortcut");
    CHECK(t.w.editor.recording() == Slot::dictation && t.w.stage.find("Cancel recording"));
    t.w.keys.hold(mod::left_ctrl | mod::left_opt);
    t.w.keys.press(key::k, mod::left_ctrl | mod::left_opt);
    CHECK_EQ(t.s().hotkey.text(), "custom:auto:ctrl+opt+K");
    t.w.refresh();
    t.w.stage.pointer(t.w.stage.find("Reset shortcut")->rect.center());  // The button is in the row. The window draws only the control with the pointer again.
    CHECK_EQ(t.w.stage.ui().hovered(), t.w.stage.find("Reset shortcut")->id);
    CHECK(t.w.stage.press("Reset shortcut") && t.s().hotkey == Binding::dictation());

    t.w.stage.press("Dictation shortcut");
    t.w.stage.press("Dictation shortcut");
    CHECK(!t.w.editor.recording());
    t.w.stage.press("Dictation shortcut");
    t.w.stage.press("Cancel recording");
    CHECK(!t.w.editor.recording() && t.s().hotkey == Binding::dictation());
}

TEST("the way to press the shortcut, and its side") {
    GeneralTest t;
    CHECK(t.w.stage.press("Shortcut mode: Tap") && t.s().hotkey.press == Press::tap);
    CHECK(t.w.stage.press("Shortcut mode: 2× tap") && t.s().hotkey.press == Press::double_tap);
    CHECK(t.w.stage.press("Which ⌥ key: Right") && t.s().hotkey == Binding{ .opt = Side::right, .press = Press::double_tap });
    CHECK(t.w.stage.press("Reset shortcut") && t.s().hotkey == Binding{ .opt = Side::any, .press = Press::double_tap });
    (void) t.w.settings.update([](Settings & s) { s.hotkey = { .opt = Side::any, .key = key::k }; });
    t.w.refresh();
    CHECK(!t.w.stage.find("Which ⌥ key: Right"));
}

TEST("lists of the General page open one at a time") {
    GeneralTest t(kTall);
    Stage &     stage = t.w.stage;
    const auto  press = [&](std::string_view label) { return stage.press(label) && (stage.advance(1), true); };
    CHECK(press("Speech model") && stage.find("Qwen3-ASR 1.7B") && !stage.find("System Default"));
    CHECK(press("Microphone") && !stage.find("Qwen3-ASR 1.7B"));
    CHECK_EQ(stage.find("Microphone")->value, "Default (MacBook Pro Microphone)");
    CHECK(press("USB Podcast Mic") && t.s().mic_uid == "usb-mic" && !stage.find("Studio Display Microphone"));
    CHECK_EQ(stage.find("Microphone")->value, "USB Podcast Mic");
    t.inputs.devices.pop_back();
    t.w.refresh();
    CHECK_EQ(stage.find("Microphone")->value, "System Default");

    // A model with one language has no row for it.
    CHECK(!stage.find("Language"));
    CHECK(press("Speech model") && press("Cohere Transcribe 2.0"));
    CHECK(t.models->selected()->file.starts_with("cohere") && stage.find("Speech model")->value == "Cohere Transcribe 2.0");
    CHECK(press("Language") && press("German") && t.s().model_lang == "de" && stage.find("Language")->value == "German");

    CHECK(press("Sound effects") && press("Thock") && press("Kalimba"));
    CHECK(t.sounds == std::vector{ Sound::thock, Sound::kalimba } && t.s().sfx_preset == Sound::kalimba && stage.find("Thock"));
    stage.key(key::escape);
    stage.advance(1);
    CHECK(!stage.find("Thock") && !t.w.closed);
    stage.key(key::escape);
    CHECK(t.w.closed);
}

TEST("a model that nobody uses goes to the Trash after a question") {
    GeneralTest                t(kTall);
    Stage &                    stage = t.w.stage;
    constexpr std::string_view kQwen = "Qwen3-ASR 1.7B", kCohere = "Cohere Transcribe 2.0", kAsk = "Delete 1 MB?";
    const auto                 trash = [](std::string_view name) { return std::format("Move {} to Trash", name); };
    const auto                 shows = [&](std::string_view label) { return stage.find(label) != nullptr; };
    const auto                 click = [&](std::string_view label) { return shows(label) && (stage.click(stage.find(label)->rect.center()), true); };
    const auto                 note  = [&] { return stage.find("Dictation shortcut")->value; };
    const std::string          folder = t.w.dir / "models";
    const auto                 open  = [&] { return click("Speech model") && (stage.advance(1), shows(kQwen)); };
    CHECK(open());

    // The selected model has no button, and also a model that the app has in memory.
    CHECK(!shows(trash("Parakeet 0.6B")) && shows(trash(kQwen)) && shows(trash(kCohere)));
    t.in_memory = folder + "/cohere-transcribe-2.0-Q8_0.gguf";
    t.w.refresh();
    CHECK(!shows(trash(kCohere)));
    t.in_memory.clear();

    // The first click asks. Then each click on another place keeps the file.
    CHECK(click(trash(kQwen)) && shows(kAsk) && !shows(trash(kQwen)) && t.trashed.empty());
    CHECK_EQ(stage.find("Speech model")->rect.right() - stage.find(kAsk)->rect.right(), size::row_pad);
    CHECK(click(kQwen) && !shows(kAsk) && shows(kQwen) && t.models->selected()->name == "Parakeet 0.6B");
    CHECK(click(trash(kQwen)) && click("Middle-click dictation") && !shows(kAsk) && shows(trash(kQwen)) && t.s().middle_mouse_dictation);
    CHECK(click(trash(kQwen)) && (stage.click({ 700, 30 }), !shows(kAsk)));
    CHECK(click(trash(kQwen)) && click(trash(kCohere)) && shows(kAsk) && shows(trash(kQwen)) && !shows(trash(kCohere)));
    CHECK(click("Speech model") && (stage.advance(1), open()) && !shows(kAsk));
    CHECK(click(trash(kQwen)) && (stage.key(key::escape), stage.advance(1), !shows(kQwen)) && !t.w.closed && open() && !shows(kAsk));
    CHECK(click(trash(kQwen)) && (stage.pointer({ 700, 30 }), stage.key(key::down), shows(kAsk)) && click(kCohere) && t.models->selected()->name == kCohere);
    CHECK((stage.advance(1), open()) && !shows(kAsk) && shows(trash("Parakeet 0.6B")) && t.trashed.empty());
    // The app needs the model before the second click.
    CHECK(click(trash(kQwen)));
    t.in_memory = folder + "/Qwen3-ASR-1.7B-Q8_0.gguf";
    t.w.refresh();
    CHECK(!shows(kAsk));
    t.in_memory.clear();
    t.w.refresh();
    CHECK(!shows(kAsk) && shows(trash(kQwen)));

    // The second click.
    t.no_trash = true;
    CHECK(click(trash(kQwen)) && click(kAsk) && !shows(kAsk) && note() == "Could not move model to Trash" && shows(trash(kQwen)));
    t.no_trash = false;
    CHECK(click(trash(kQwen)) && click(kAsk) && note() == "Moved Qwen3-ASR 1.7B to Trash");
    CHECK(t.trashed == std::vector{ folder + "/Qwen3-ASR-1.7B-Q8_0.gguf" } && t.models->installed().size() == 2);
    CHECK(!shows(trash(kQwen)) && stage.find(kQwen)->value == "Download · 2.1 GB");  // The user can get it again.
}

TEST("the apps for the Return key") {
    GeneralTest t(kTall, { "parakeet-unified-en-0.6b-Q8_0.gguf" }, [](GeneralTest &, TestWindow & w) { (void) w.settings.update([](Settings & s) { s.auto_submit_apps = { "ai.opencode.desktop" }; }); });
    Stage &     stage = t.w.stage;
    const auto  value = [&] { return stage.find("Auto-submit")->value; };
    CHECK_EQ(value(), "OpenCode Rune");
    stage.press("Auto-submit");
    stage.advance(1);
    CHECK(stage.press("Slack") && value() == "2 apps" && t.s().auto_submit_apps.back() == "com.tinyspeck.slackmacgap");
    CHECK(stage.press("OpenCode Rune") && value() == "Slack" && stage.press("Slack") && value() == "Off" && t.s().auto_submit_apps.empty());
    (void) t.w.settings.update([](Settings & s) { s.auto_submit_apps = { "com.example.chat" }; });
    t.w.refresh();
    CHECK_EQ(value(), "1 apps");
}

TEST("the state of the speech model") {
    GeneralTest t(kTall);
    const auto  value = [&](Speech::State s) { return t.speech = s, t.w.refresh(), t.w.stage.find("Speech model")->value; };
    CHECK_EQ(value(Speech::State::ready), "Parakeet 0.6B");
    CHECK_EQ(value(Speech::State::empty), "Parakeet 0.6B");
    CHECK_EQ(value(Speech::State::loading), "Loading…");
    CHECK_EQ(value(Speech::State::failed), "Unavailable");

    GeneralTest none(kTall, {});
    none.speech = Speech::State::failed;
    none.w.stage.advance(1);
    CHECK_EQ(none.w.stage.find("Speech model")->value, "Not installed");
    CHECK_EQ(none.w.stage.find("Parakeet 0.6B")->value, "Download · 697 MB");  // The list is open.
}

TEST("each switch of the General page changes its setting") {
    GeneralTest t(kTall);
    const std::pair<const char *, bool Settings::*> rows[] = {
        { "Clean up speech", &Settings::cleanup_enabled }, { "Show Dock icon", &Settings::show_dock_icon }, { "Avoid Bluetooth mic", &Settings::avoid_bt_hfp },
        { "Keep mic ready", &Settings::keep_mic_open }, { "Keep recordings", &Settings::save_audio }, { "Spoken commands", &Settings::commands_enabled }, { "Smart continuation", &Settings::ax_continuation_enabled },
        { "Screen vocabulary", &Settings::screen_vocab_enabled }, { "App-specific modes", &Settings::app_modes_enabled }, { "Caps Lock dictation", &Settings::caps_lock_dictation },
        { "Middle-click dictation", &Settings::middle_mouse_dictation },
    };
    for (const auto & [title, on] : rows) {
        const bool before = t.s().*on;
        CHECK(t.w.stage.press(title) && t.s().*on != before);
        CHECK(t.w.stage.press(title) && t.s().*on == before);
    }
    const auto login = [&] { return t.w.stage.advance(0.01), t.w.stage.find("Launch at login")->value; };
    CHECK(t.w.stage.press("Launch at login") && login() == "1" && run_until([&] { return t.at_login.load(); }));
    t.refuses = true;
    CHECK(run_until([&] { return t.w.stage.press("Launch at login"), login() == "0"; }) && run_until([&] { return login() == "1"; }) && t.at_login);
    CHECK(t.w.stage.press("Pause shortcuts") && t.w.shortcuts.paused());
    CHECK(t.w.stage.press("Other audio: Muffle") && t.s().while_dictating_media == OtherAudio::muffle);
}

TEST("the shortcuts for paste and cancel") {
    GeneralTest t(kTall);
    Stage &     stage = t.w.stage;
    CHECK(stage.press("Tap ⌥ ⇧ V") && t.w.editor.recording() == Slot::paste_last && stage.find("Press shortcut…"));
    t.w.keys.press(key::v, mod::left_cmd | mod::left_ctrl);
    CHECK_EQ(t.s().paste_last_hotkey->keys(), "⌃ ⌘ V");
    CHECK(stage.press("Clear shortcut") && !t.s().paste_last_hotkey && stage.find("Not set"));
    CHECK(stage.press("Clear shortcut") && !t.s().cancel_hotkey.escape);
    CHECK(stage.press("Reset shortcut") && t.s().paste_last_hotkey == Binding::paste_last());
    CHECK(stage.press("Reset shortcut") && t.s().cancel_hotkey.escape && stage.find("Esc"));
}

TEST("extra shortcuts for the dictation") {
    GeneralTest t({ .size = { 880, 3200 } });
    Stage &     stage = t.w.stage;
    const auto  extra = [&] { return *setting_text(t.s(), "extra_dictation_hotkeys"); };
    const auto  count = [&](std::string_view label) { return std::ranges::count(stage.ui().nodes(), label, &AxNode::label); };
    const auto  type  = [&](KeyCode k) { t.w.keys.press(k, mod::fn), t.w.refresh(); };
    // The rows of the main shortcut come first.
    const auto press = [&](std::string_view label, int skip) {
        for (const AxNode & n : stage.ui().nodes())
            if (n.label == label && skip-- == 0) return stage.send({ .kind = Event::Kind::activate, .target = n.id }), true;
        return false;
    };
    CHECK(stage.press("Add") && t.w.editor.recording() == extra_slot(0) && stage.press("Cancel recording") && !t.w.editor.recording() && extra().empty());
    CHECK(stage.press("Add") && !stage.find("Add"));
    type(key::end);
    CHECK(extra() == "custom:auto:End" && stage.find("End") && count("Remove shortcut") == 1);
    CHECK(press("Shortcut mode: Tap", 1) && extra() == "custom:tap:End" && t.s().hotkey == Binding::dictation());
    // The keys change, and the way to press them stays.
    CHECK(stage.press("End") && t.w.editor.recording() == extra_slot(0));
    type(key::home);
    CHECK_EQ(extra(), "custom:tap:Home");
    for (const KeyCode k : { key::end, key::page_up, key::page_down }) CHECK(stage.press("Add")), type(k);
    CHECK(count("Remove shortcut") == 4 && !stage.find("Add"));
    CHECK(press("Remove shortcut", 1) && extra() == "custom:tap:Home custom:auto:PageUp custom:auto:PageDown" && stage.find("Add"));
}

TEST("missing permissions, updates, and setup") {
    GeneralTest t(kTall, { "parakeet-unified-en-0.6b-Q8_0.gguf" }, [](GeneralTest & g, TestWindow &) { g.missing = { Permission::input_monitoring, Permission::microphone }; });
    Stage &     stage = t.w.stage;
    CHECK(t.watch.use_count() == 2 && stage.press("Open Settings"));
    CHECK(t.asked == std::vector{ Permission::microphone });
    t.missing.clear();
    t.w.refresh();
    CHECK(t.watch.use_count() == 1 && !stage.find("Open Settings"));

    // The official app hears the same keys. The warning goes away with it.
    t.hex = AppInfo{ "Hex", "anomaly.hex", 77 };
    t.w.refresh();
    CHECK(stage.press("Quit Hex") && t.quits == std::vector{ 77 });
    CHECK(run_until([&] { return stage.advance(0.01), !stage.find("Quit Hex"); }));

    CHECK(!stage.find("Check"));
    t.update = { "Check for Updates…", "0.1.0 · Beta", "Check" };
    t.w.refresh();
    CHECK(stage.press("Check") && t.updates == 1);
    CHECK(stage.press("Run setup") && t.setups == 1 && !stage.find("Import"));

    CHECK(stage.press("Copy prompt"));
    CHECK_EQ(clipboard::text(), agent_prompt());
    CHECK(agent_prompt().contains("- `/Applications/Cex.app/Contents/MacOS/cex --meetings list` — list"));
    t.can_import = true;
    t.w.refresh();
    if (CHECK(stage.press("Import"))) t.import("Imported 3 transcripts from Hex.");
}

TEST("the level of the microphone needs a new picture only after a change of the bars") {
    GeneralTest t;
    int         redraws = 0;
    t.w.view.redraw = [&] { ++redraws; };
    t.level(0.16f);
    t.level(0.15f);
    CHECK_EQ(redraws, 1);
    for (int i = 0; i < 20; ++i) t.level(0);
    CHECK_EQ(redraws, 3);
    // Keys that are not in the shortcut change nothing.
    t.w.keys.hold(mod::left_cmd);
    t.w.keys.press(key::k);
    CHECK_EQ(redraws, 3);
    t.w.keys.hold(mod::left_opt);
    CHECK_EQ(redraws, 4);
}

TEST("pictures of the General page") {
    const auto level = [](GeneralTest & t) { t.level(0.16f), t.w.stage.advance(1); };
    for (const auto & [name, dark, skin] : { std::tuple("general", true, Skin::holy), { "general-light", false, Skin::holy }, { "general-standard", true, Skin::standard }, { "general-blood", true, Skin::blood } }) {
        GeneralTest t({ dark, skin });
        level(t);
        t.w.picture(name);
    }
    const auto demo = [&](std::string_view name, const std::function<void(GeneralTest &)> & f, const TestLook & look = {}, const GeneralTest::Before & before = {}) {
        GeneralTest t(look, { "parakeet-unified-en-0.6b-Q8_0.gguf", "Qwen3-ASR-1.7B-Q8_0.gguf", "cohere-transcribe-2.0-Q8_0.gguf" }, before);
        level(t);
        f(t);
        t.w.stage.advance(1);
        t.w.picture(name);
    };
    const auto press = [](std::string_view label) { return [label](GeneralTest & t) { CHECK(t.w.stage.press(label)); }; };
    demo("general-model", press("Speech model"));
    const auto ask = [](GeneralTest & t) {
        CHECK(t.w.stage.press("Speech model"));
        t.w.stage.advance(1);
        CHECK(t.w.stage.press("Move Qwen3-ASR 1.7B to Trash"));
    };
    demo("general-model-trash", ask);
    demo("general-model-trash-light", ask, { false });
    demo("general-model-narrow", ask, { .size = { 660, 660 } });
    demo("general-mic", press("Microphone"));
    demo("general-recording", press("Dictation shortcut"));
    const GeneralTest::Before custom = [](GeneralTest &, TestWindow & w) { (void) w.settings.update([](Settings & s) { s.hotkey = { .ctrl = Side::any, .opt = Side::any, .key = key::k }; }); };
    demo("general-custom", [](GeneralTest &) {}, {}, custom);
    demo("general-holy-custom", [](GeneralTest &) {}, { true, Skin::holy }, custom);
    demo("general-banner", [](GeneralTest &) {}, {}, [](GeneralTest & t, TestWindow &) { t.missing = { Permission::microphone, Permission::accessibility, Permission::input_monitoring }; });
    demo("general-banner-plus", [](GeneralTest &) {}, { false, Skin::standard, { 660, 660 } }, [](GeneralTest & t, TestWindow &) {
        t.missing = { Permission::accessibility };
        t.control = { "System & App Protection Override", true };
        t.hex     = AppInfo{ "Hex", "anomaly.hex", 77 };
    });
    demo("general-lid", press("Microphone"), {}, [](GeneralTest & t, TestWindow &) { t.inputs.lid_closed = t.inputs.devices[0].built_in = true; });
    demo("general-loading", [](GeneralTest & t) { t.speech = Speech::State::loading; });
    demo("general-german", [](GeneralTest &) {}, {}, [](GeneralTest &, TestWindow & w) { (void) w.settings.update([&](Settings & s) { s.model_path = w.dir / "models/Qwen3-ASR-1.7B-Q8_0.gguf", s.model_lang = "de"; }); });
    demo("general-bottom", [](GeneralTest & t) { t.w.stage.key(key::end); }, {}, [](GeneralTest & t, TestWindow & w) {
        t.can_import = true;
        (void) w.settings.update([](Settings & s) { s.paste_last_hotkey.reset(); });
    });
    const GeneralTest::Before extra = [](GeneralTest &, TestWindow & w) { (void) w.settings.update([](Settings & s) { s.extra_dictation_hotkeys = { *Binding::parse("custom:auto:End"), *Binding::parse("right-option-tap") }; }); };
    demo("general-extra", [](GeneralTest & t) { t.w.stage.key(key::end); }, {}, extra);
    demo("general-extra-light", [](GeneralTest & t) { t.w.stage.key(key::end), t.w.stage.press("Add"); }, { false }, extra);
    const auto keys = [](KeyCode key, std::string_view text) { return [=](GeneralTest & t) { t.w.stage.key(key, mod::left_cmd), t.w.stage.type(text); }; };
    for (const auto & [ending, dark] : { std::pair("", true), { "-light", false } }) {
        demo(std::format("general-find{}", ending), keys(key::k, ""), { dark });
        demo(std::format("general-find-hotkey{}", ending), keys(key::k, "hotkey"), { dark });
        demo(std::format("general-shortcuts{}", ending), keys(key::slash, ""), { dark });
    }
}

}  // namespace cex
