#include "pictures.hpp"

#include "../base/args.hpp"
#include "../hud/renderer.hpp"

#include <CoreFoundation/CoreFoundation.h>
#include <cstdlib>
#include <unistd.h>

namespace cex {
namespace {
using namespace ui;

// The app in a data folder of its own, with three dictations, two meetings, and some rules.
class SampleApp : NoCopy {
  public:
    explicit SampleApp(Process & process, Appearance look, Skin skin) : folder_(make_folder()) {
        ::setenv("CEX_HOME", folder_.c_str(), 1);
        SettingsStore settings(data_path("settings.json"));
        (void)settings.update([&](Settings & s) {
            s.appearance = look, s.theme = skin;
            s.first_launch_done = s.meetings_enabled = s.hide_menu_bar_icon = true;
            s.keep_mic_open = s.show_dock_icon = false;
            s.replacements = { { "para keet", "Parakeet" }, { "open code", "OpenCode" } };
            s.vocabulary   = { { "Kubernetes", {} }, { "WindowHost", {} } };
            s.snippets     = { { "my address", "1 Infinite Loop, Cupertino" } };
        });
        add_history();
        add_meetings(*settings);
        app_.emplace(process, commands_, AppOptions{ .hidden = true, .no_model = true, .no_hotkey = true });
    }
    ~SampleApp() {
        app_.reset();
        (void)remove_tree(folder_);
    }
    [[nodiscard]] App & app() { return *app_; }

  private:
    static std::string make_folder() {
        char name[] = "/tmp/cex-picture-XXXXXX";
        return ::mkdtemp(name) ? name : throw std::runtime_error("cannot make a folder in /tmp");
    }
    static void add_history() {
        const int64_t now   = now_ms();
        const Entry   all[] = {
            { .created_ms = now - 10'800'000, .audio_ms = 3450, .asr_ms = 44, .text = "Right Option holds to dictate and never steals focus from the active editor.", .app = "dev.zed.Zed", .model = "parakeet-unified-en-0.6b-Q8_0.gguf" },
            { .created_ms = now - 1'260'000, .audio_ms = 4120, .asr_ms = 52, .text = "Parakeet runs on Metal while vDSP computes the mel spectrogram.", .app = "com.tinyspeck.slackmacgap", .model = "parakeet-unified-en-0.6b-Q8_0.gguf" },
            { .created_ms = now - 95'000, .audio_ms = 2840, .asr_ms = 39, .cleanup_ms = 4, .text = "Ship the new audio pipeline before Friday.", .app = "com.apple.TextEdit",
              .raw = "um ship the new audio pipeline before before Friday", .model = "parakeet-unified-en-0.6b-Q8_0.gguf" },
        };
        (void)History::append(data_path("history.cexlog"), all);
    }
    static void add_meetings(const Settings & s) {
        const auto library = MeetingLibrary::standard(s);
        const auto add     = [&](std::string id, std::string title, std::string app, int64_t ago, int64_t length, std::initializer_list<MeetingLine> lines) {
            Meeting m{ .id = std::move(id), .title = std::move(title), .status = MeetingStatus::complete, .created_at_ms = now_ms() - ago, .duration_ms = length, .app = std::move(app), .speakers = { { "s1", "Alex" } } };
            m.folder = library.root + "/" + m.id;
            if (make_folders(m.folder)) (void)library.publish(m, lines);
        };
        using enum MeetingTrack;
        add("sample-1", "Release Review", "Slack huddles", 1'800'000, 1'110'000,
            { { system, 4000, 9200, "Did the recording survive the change of the headphones?", "s1" },
              { microphone, 10'100, 17'400, "Yes, the track continues, and the file has silence for the gap.", "" },
              { system, 18'500, 25'000, "Nice. Then we can ship the beta after lunch.", "s1" } });
        add("sample-2", "Design Sync", "Zoom", 82'000'000, 1'480'000, { { system, 2000, 8400, "The pill grows with the words now.", "s1" } });
    }

    std::string        folder_;
    Commands           commands_;
    std::optional<App> app_;
};

// The main window on a stage, with its three buttons.
Stage window_stage(App & app, Tab tab, const Theme & theme, Size size) {
    return Stage([view = std::shared_ptr(app.view()), tab, opened = false](Ui & ui) mutable {
        if (!std::exchange(opened, true)) view->open(ui, tab);
        view->draw(ui);
        for (const auto & [x, color] : { std::pair(26.f, 0xff5f57u), { 49.f, 0xfebc2eu }, { 72.f, 0x28c840u } }) ui.canvas().fill({ x - 7, 19, 14, 14 }, rgb(color), 7);
    }, size, theme);
}

// The HUD above a quiet desktop. `now` tells what it shows at each time.
struct HudScene {
    std::unique_ptr<hud::Renderer>             renderer;
    hud::Indicator                             pill;
    std::function<hud::Indicator::Now(double)> now;

    void step(double time, float dt) { pill.step(dt, now(time), { hud::kWindow.w / 2, 84 }); }
    void draw(Ui & ui) {
        const Rect r = ui.bounds();
        ui.canvas().fill(r, Gradient{ rgb(0x23262e), rgb(0x0e0f13) });
        hud::Sketch s;
        s.alpha = pill.alpha();
        pill.draw(s);
        ui.canvas().image(r, renderer->picture(s, r.size(), ui.canvas().scale()), 0, Fit::stretch);
    }
};
Result<std::shared_ptr<HudScene>> hud_scene(const Settings & s, bool words) {
    auto renderer = hud::Renderer::make();
    if (!renderer) return std::unexpected(renderer.error());
    auto scene       = std::make_shared<HudScene>(std::move(*renderer));
    scene->pill.look = hud::Look::of(s, words);
    return scene;
}

// The main loop runs for a moment: some pages read their files on another thread.
void wait_for_pages() { CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.25, false); }

std::optional<hud::Mode> parse_mode(std::string_view text) {
    constexpr std::string_view kWords[] = { "hidden", "listening", "processing", "error" };
    const auto                 at       = std::ranges::find(kWords, text) - kWords;
    return at < std::ssize(kWords) ? std::optional(hud::Mode(at)) : std::nullopt;
}
// "880x660"
template <char Between> std::optional<Size> parse_pair(std::string_view text) {
    const auto parts = split(text, Between);
    if (parts.size() != 2) return {};
    const auto w = parse_number<int>(parts[0]), h = parse_number<int>(parts[1]);
    return w && h ? std::optional(Size{ float(*w), float(*h) }) : std::nullopt;
}

// --- One picture ------------------------------------------------------------------------------------------------

CommandResult render(Process & process, Args & args, const std::string & path) {
    const auto       skin  = args.value("--theme", parse_name<Skin>, "holy|standard|blood").value_or(Skin::holy);
    const Appearance look  = args.flag("--light") ? Appearance::light : Appearance::dark;
    const auto       size  = args.value("--size", parse_pair<'x'>, "WIDTHxHEIGHT").value_or(Size{ size::window_w, size::window_h });
    const auto       at    = args.value("--pointer", parse_pair<','>, "X,Y");
    const auto       press = args.value("--press"), type = args.value("--type"), text = args.value("--text"), says = args.value("--message");
    const auto       mode  = args.value("--mode", parse_mode, "hidden|listening|processing|error").value_or(hud::Mode::listening);
    const auto       level = args.value("--level", parse_number<int>, "0..100").value_or(40);
    const auto       scope = args.value("--scope", parse_name<Scope>, "hex-pearl|hex-ember|ghost-matrix|silk-braid|horizon-line");
    const auto       view  = args.word().value_or("general");
    const auto       tab   = parse_name<Tab>(view);
    if (const auto why = args.mistake()) return { 2, {}, *why + "\n" };
    if (!tab && view != "hud") return { 2, {}, std::format("unknown view '{}' (expected hud or a page, such as general)\n", view) };

    Result<> saved;
    if (tab) {
        SampleApp sample(process, look, skin);
        Stage     stage = window_stage(sample.app(), *tab, make_theme(look == Appearance::dark, skin), size);
        wait_for_pages();
        stage.advance(1);
        if (press && !stage.press(*press)) return { 1, {}, std::format("the page has no control '{}'\n", *press) };
        if (type) stage.type(*type);
        if (at) stage.pointer({ at->w, at->h });
        if (press || type || at) wait_for_pages(), stage.advance(1);
        saved = stage.save_png(path);
    } else {
        Settings s;
        if (scope) s.scope = *scope;
        const auto scene = hud_scene(s, text.has_value());
        if (!scene) return { 1, {}, scene.error().message + "\n" };
        (*scene)->now = [&](double) { return hud::Indicator::Now{ .mode = mode, .level = level / 100.f, .text = text.value_or(""), .message = says.value_or(mode == hud::Mode::error ? "No speech was detected" : "") }; };
        for (int i = 0; i < 90; ++i) (*scene)->step(i / 60., 1 / 60.f);
        saved = Stage([&](Ui & ui) { (*scene)->draw(ui); }, hud::kWindow, make_theme(true)).save_png(path);
    }
    return saved ? CommandResult{ 0, path + "\n", {} } : CommandResult{ 1, {}, saved.error().message + "\n" };
}

// --- Many pictures ----------------------------------------------------------------------------------------------

// What the user does in a scene of the main window, and when.
struct Step {
    double                       at;  // Seconds.
    std::function<void(Stage &)> act;
};
struct WindowScene {
    std::string_view  name;
    double            seconds;
    Tab               tab;
    std::vector<Step> steps;
};
std::vector<WindowScene> window_scenes() {
    const auto press = [](std::string_view label) { return [label](Stage & s) { s.press(label); }; };
    const auto type  = [](std::string_view text) { return [text](Stage & s) { s.type(text); }; };
    const auto key   = [](KeyCode k, Mods mods = 0) { return [k, mods](Stage & s) { s.key(k, mods); }; };
    std::vector<Step> tour;
    for (const TabInfo & t : kTabs) tour.push_back({ 0.6 * double(tour.size() + 1), press(t.title) });
    return {
        { "sidebar", 5.6, Tab::general, tour },
        { "find", 4, Tab::general, { { 0.5, key(key::k, mod::cmd) }, { 1.0, type("h") }, { 1.2, type("hot") }, { 1.4, type("hotkey") }, { 3.4, key(key::escape) } } },
        { "shortcuts", 3, Tab::general, { { 0.5, key(key::slash, mod::cmd) }, { 2.5, key(key::escape) } } },
        { "history", 4, Tab::history, { { 0.8, press("Raw") }, { 1.8, press("Diff") }, { 2.8, press("Final") } } },
        { "appearance", 6, Tab::appearance, { { 3, press("Waveform") } } },
    };
}

// A dictation of 4.2 seconds: the pill appears, the user speaks, the model works, and the pill goes away.
std::optional<std::function<hud::Indicator::Now(double)>> hud_story(std::string_view name) {
    using enum hud::Mode;
    const bool words = name == "hud-words", fails = name == "hud-error";
    if (name != "hud" && !words && !fails) return {};
    return [=](double t) -> hud::Indicator::Now {
        const auto f = static_cast<float>(t);
        if (t < 0.4 || t > 3.8) return {};
        if (t < 3) return { .mode = listening, .level = hud::demo_voice(f), .text = words ? hud::demo_words(f + 0.6f) : "" };
        if (fails) return { .mode = error, .message = "No speech was detected" };
        return { .mode = processing, .text = words ? hud::demo_words(3.6f) : "" };
    };
}

CommandResult record(Process & process, Args & args, const std::string & folder) {
    constexpr int kFast = 60;  // Frames for each second of the animations.
    const auto    name  = args.value("--scene").value_or("hud");
    const auto    count = args.value("--frames", [](std::string_view t) { return parse_number<int>(t).and_then([](int n) { return n >= 1 && n <= 3600 ? std::optional(n) : std::nullopt; }); }, "1..3600");
    const auto    fps   = args.value("--fps", [](std::string_view t) { return parse_number<int>(t).and_then([](int n) { return n >= 1 && kFast % n == 0 ? std::optional(n) : std::nullopt; }); }, "a divisor of 60").value_or(kFast);
    const bool    light = args.flag("--light");
    if (const auto why = args.mistake()) return { 2, {}, *why + "\n" };
    if (const auto made = make_folders(folder); !made) return { 1, {}, made.error().message + "\n" };

    const auto save = [&](Stage & stage, double seconds, const std::function<void(double)> & step) -> CommandResult {
        const int frames = count.value_or(static_cast<int>(seconds * fps));
        for (int i = 0; i < frames; ++i) {
            step(double(i) / fps);
            stage.advance(1. / fps - 1e-6);
            if (const auto saved = stage.save_png(std::format("{}/frame_{:04}.png", folder, i)); !saved) return { 1, {}, saved.error().message + "\n" };
        }
        return { 0, std::format("{} frames in {}\n", frames, folder), {} };
    };
    if (auto story = hud_story(name)) {
        const auto scene = hud_scene(Settings{}, name == "hud-words");
        if (!scene) return { 1, {}, scene.error().message + "\n" };
        (*scene)->now = std::move(*story);
        Stage stage([&](Ui & ui) { (*scene)->draw(ui); }, hud::kWindow, make_theme(true));
        return save(stage, 4.2, [&](double t) {
            for (int i = 0; i < kFast / fps; ++i) (*scene)->step(t + double(i) / kFast, 1.f / kFast);
        });
    }
    const auto all  = window_scenes();
    const auto what = std::ranges::find(all, name, &WindowScene::name);
    if (what == all.end()) return { 2, {}, std::format("unknown scene '{}' (expected hud, hud-words, hud-error, {})\n", name, join(all | std::views::transform(&WindowScene::name), ", ")) };
    SampleApp sample(process, light ? Appearance::light : Appearance::dark, Skin::holy);
    Stage     stage = window_stage(sample.app(), what->tab, make_theme(!light, Skin::holy), { size::window_w, size::window_h });
    wait_for_pages();
    size_t next = 0;
    return save(stage, what->seconds, [&](double t) {
        for (; next < what->steps.size() && what->steps[next].at <= t; ++next) what->steps[next].act(stage), wait_for_pages();
    });
}

}  // namespace

CommandResult draw_pictures(Process & process, CommandWords words) {
    Args       args(words.subspan(1));
    const auto to = args.word();
    if (!to) return { 2, {}, std::format("{} requires a path\n", words[0]) };
    return words[0] == "--headless-render" ? render(process, args, std::string(*to)) : record(process, args, std::string(*to));
}

}  // namespace cex
