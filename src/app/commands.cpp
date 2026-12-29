// What other programs can ask: the control socket (`cex start`), and the local HTTP API.
#include "app.hpp"

#include "../meetings/commands.hpp"
#include "../meetings/control.hpp"
#include "../net/api.hpp"
#include "../system/clipboard.hpp"

namespace cex {
namespace {

// The words of Hex 4 for these states, because the same scripts read them.
constexpr std::string_view kDictation[] = { "hidden", "listening", "processing", "error" };
constexpr std::string_view kCapture[]   = { "idle", "picking", "countdown", "capturing" };
constexpr std::string_view kRecording[] = { "idle", "starting", "recording", "paused", "stopping" };
constexpr std::string_view kAccess[]    = { "unknown", "denied", "granted" };
constexpr std::pair<std::string_view, Permission> kPermissions[] = { { "microphone", Permission::microphone }, { "accessibility", Permission::accessibility }, { "input_monitoring", Permission::input_monitoring },
                                                                     { "screen_recording", Permission::screen_recording }, { "system_audio", Permission::system_audio }, { "calendar", Permission::calendar } };
template <class E> std::string word_of(std::span<const std::string_view> words, E value) { return std::string(words[std::to_underlying(value)]); }

// The names of the tabs, and other words for them.
std::optional<Tab> tab_of(std::string_view name) {
    if (name.empty() || name == "settings") return Tab::general;
    if (name == "appicon" || name == "app-icon" || name == "icon") return Tab::appearance;
    if (name == "vocab") return Tab::vocabulary;
    if (name == "replacements") return Tab::modes;
    return parse_name<Tab>(name);
}

}  // namespace

void App::connect_commands() {
    using Phase = Take::Phase;
    add_store_commands(commands_, settings_, history_);
    const auto state = [this] {
        const auto    asr   = keeper_.resting() ? Speech::State::ready : speech_.state();
        const Speech *live  = keeper_.live(true);
        const Model * model = models_.selected();
        return AppState{ .mode          = word_of(kDictation, dictation_.status().phase),
                         .asr           = asr == Speech::State::ready ? "ready" : asr == Speech::State::loading ? "loading" : "unavailable",
                         .pause         = shortcuts_.paused() ? "paused" : "running",
                         .model         = keeper_.file(),
                         .sample_rate   = microphone_.rate(),
                         .draft_ready   = live && live != &speech_ && live->state() == Speech::State::ready,
                         .hud_visible   = hud_.visible(),
                         .window_open   = window_.tab() || guide_.is_open(),
                         .secure_input  = keys_out_->secure_input(),
                         .cleanup_ready = cleanup_.ready(),
                         .live_preview  = settings_->live_preview.value_or(model && model->streams) };
    };
    add_state_commands(commands_, settings_, state);
    add_status_command(commands_, [this, state] {
        AppStatus s{ .state = state() };
        if (const Meeting * m = meetings_.current()) s.meeting = name_of(m->status), s.meeting_id = m->id, s.meeting_title = m->shown_title(), s.meeting_ms = m->length_ms(now_ms());
        for (const auto & [name, p] : kPermissions) s.permissions.emplace_back(name, kAccess[std::to_underlying(permissions_[p])]);
        return s;
    });
    add_login_command(commands_, starts_at_login, set_starts_at_login);
    add_dictation_commands(commands_, { .now =
                                            [this] {
                                                const Phase p = dictation_.take().phase;
                                                return p == Phase::idle ? DictationHooks::idle : p == Phase::listening ? DictationHooks::recording : DictationHooks::finishing;
                                            },
                                        .start      = [this] { dictation_.start(true, Clock::now()); },
                                        .stop       = [this] { dictation_.stop(Clock::now()); },
                                        .cancel     = [this] { dictation_.cancel(); },
                                        .quit       = [this] { return on_main([this] { process_.quit(); }), !busy(); },
                                        .quitting   = [this] { return quits_; },
                                        .busy       = [this] { return busy() || meetings_.current(); },
                                        .paste_last = [this] { return picker_.paste_latest(); } });
    add_window_commands();
    add_model_commands();
    add_capture_commands();
    commands_.on("meeting", [this](std::string words) { return meeting_reply(meetings_, settings_, std::move(words)); });
    commands_.on("meeting copy-last", [this]() -> Task<Reply> {
        const auto before = clipboard::change_count();
        co_await calls_.copy_last();
        co_return clipboard::change_count() != before ? Reply("ok copied") : fail("no meeting has a transcript");
    });
}

void App::add_window_commands() {
    const auto open = [this](Tab tab) { open_window(tab); };
    commands_.on("settings", [open] { return open(Tab::general), Reply("ok settings"); });
    commands_.on("appearance", [open] { return open(Tab::appearance), Reply("ok appearance"); });
    commands_.on("meetings", [open] { return open(Tab::meetings), Reply("ok meetings"); });
    commands_.on("window", [open](std::string name) -> Reply {
        const auto tab = tab_of(name);
        if (!tab) return fail("invalid window tab (expected general|settings|appearance|vocabulary|history|meetings|captures|modes|labs)");
        return open(*tab), std::format("ok window={}", name_of(*tab));
    });
    commands_.on("onboarding", [this](std::string words) -> Reply {
        if (!words.empty() && words != "reset") return fail("usage: onboarding [reset]");
        return std::format("ok onboarding={}", guide_.open(!words.empty()));
    });
    commands_.on("preview", [this] { return hud_.preview(hud::Mode::listening), Reply("ok preview"); });
    commands_.on("glass", [this](std::string name) { return hud_.material(name) ? Reply("ok glass=" + name) : fail("invalid glass (expected regular|clear|smoked|pure|crystal)"); });
    // For work on the shaders of the HUD while the app runs. The pages of the window have no shaders.
    struct Shaders {
        int         load = 1;
        std::string state = "ok", error = {};
    };
    const auto shaders = std::make_shared<Shaders>();
    commands_.on("reload-shaders", [this, shaders](std::string path) -> Reply {
        if (path.empty()) return fail("missing MSL path");
        *shaders = { .load = shaders->load + 1, .state = "busy" };
        start([](Task<Result<>> work, std::shared_ptr<Shaders> s) -> Task<> {
            const int  mine = s->load;
            const auto done = co_await std::move(work);
            if (mine != s->load) co_return;
            s->state = done ? "ok" : "error";
            if (!done) s->error = " msg=" + one_line(done.error().message, 400);
        }(hud_.load_shaders(std::move(path)), shaders));
        return "ok queued";
    });
    commands_.on("shader-status", [shaders] { return Reply(std::format("status={} gen={}{}", shaders->state, shaders->load, shaders->error)); });
    commands_.on("screenshot", [](std::string path) -> Reply {
        if (path.empty()) return fail("missing screenshot path");
        const auto saved = Process::save_window(path);
        return saved ? Reply("ok " + path) : std::unexpected(saved.error());
    });
}

void App::add_model_commands() {
    commands_.on("models", [this] {
        std::string out;
        for (const Model & m : models_.installed())
            std::format_to(std::back_inserter(out), "{} {} [{}] {}MB{} ({})\n", &m == models_.selected() ? "*" : " ", m.name, name_of(m.family), m.bytes / 1'000'000, m.verified ? " verified" : "", m.file);
        return Reply(out.empty() ? "none" : out);
    });
    commands_.on("model", [this](std::string query) -> Reply {
        const Model * m = models_.find(query);
        if (query.empty() || !m) return fail("{}", query.empty() ? "missing model query" : "model not found");
        const std::string name = m->name;
        return models_.select(*m), "ok warming " + name;
    });
    commands_.on("update-check", [] { return check_release_file(data_path("updater/release.json"), app_version()); });
    commands_.on("import-hex", [this]() -> Task<Reply> { co_return "ok " + co_await import_from_hex(); });
    commands_.on("import-hex --dry-run|import-hex dry", []() -> Task<Reply> {
        co_await background();
        const HexData data = read_hex(hex_folders());
        co_await main_thread();
        co_return data.settings_error.empty() ? Reply("ok dry-run " + data.summary()) : fail("{}", data.settings_error);
    });

    commands_.on("retranscribe", [this](std::string words) -> Task<Reply> {
        const auto id = parse_id(words);
        if (!id) co_return std::unexpected(id.error());
        const auto done = co_await again_.run(*id);
        co_return done ? Reply(std::format("ok retranscribed #{} ({}ms): {}", *id, done->ms, done->text)) : std::unexpected(done.error());
    });
    commands_.on("play", [this](std::string words) -> Reply {
        const auto id = parse_id(words);
        if (!id) return std::unexpected(id.error());
        const auto h = history_.open();
        const auto e = h ? h->get(*id) : std::nullopt;
        if (!e) return fail("not found");
        const std::string path = history_.recording(*e);
        if (path.empty()) return fail("no audio archived for #{}", *id);
        const auto plays = player_.play(path);
        return plays ? Reply(std::format("ok playing #{}", *id)) : std::unexpected(plays.error());
    });
    commands_.on("play stop|stop-audio", [this] { return player_.stop(), Reply("ok stopped"); });
    const auto original = [this](bool on, std::string_view text) {
        const auto done = dictation_.keep_original_sound(on);
        return done ? Reply(text) : std::unexpected(done.error());
    };
    commands_.on("take-48k", [original] { return original(true, "ok next dictation at 48000 Hz (60 s max)"); });
    commands_.on("take-48k off", [original] { return original(false, "ok normal archive"); });
}

void App::add_capture_commands() {
    using State = RecordingSession::State;
    for (const std::string_view name : { "area", "window", "screen", "text", "ocr", "record" })
        commands_.on(std::format("capture {}", name), [this, mode = *parse_name<CaptureMode>(name)] {
            return captures_.start(mode) ? Reply(std::format("ok capture={}", name_of(mode))) : fail("capture unavailable");
        });
    const auto recording = [this](std::string_view name, bool (RecordingSession::*change)(), std::string_view done, std::string_view error) {
        commands_.on(name, [this, change, done, error] { return (recording_.*change)() ? Reply(done) : fail("{}", error); });
    };
    recording("capture stop", &RecordingSession::stop, "ok stopping", "not recording");
    recording("capture pause", &RecordingSession::pause, "ok paused", "not recording");
    recording("capture resume", &RecordingSession::resume, "ok resumed", "not paused");
    commands_.on("capture cancel", [this] { return annotate_.cancel(), captures_.cancel(), recording_.cancel(), Reply("ok cancelled"); });
    commands_.on("capture annotate", [this] { return annotate_.toggle() ? Reply("ok annotate") : fail("annotate unavailable"); });
    commands_.on("capture annotate-stop", [this] { return annotate_.finish() ? Reply("ok finalizing") : fail("not annotating"); });
    commands_.on("capture annotate-cancel", [this] { return annotate_.cancel() ? Reply("ok cancelled") : fail("not annotating"); });
    commands_.on("capture annotate-status", [this] { return Reply(annotate_.status()); });
    commands_.on("capture status", [this] {
        const State       r     = recording_.state();
        const std::string phase = r != State::idle ? word_of(kRecording, r) : word_of(kCapture, captures_.phase());
        return Reply(std::format("phase={} elapsed={} format={} codec={} err={}", phase, duration_label(recording_.elapsed().count()), name_of(settings_->capture_format), name_of(settings_->capture_record_codec),
                                 captures_.last_error()));
    });
    commands_.on("capture list", [this] {
        std::string out;
        for (const Capture & c : captures_.list()) std::format_to(std::back_inserter(out), "{}\t{}\t{}\n", name_of(c.kind), c.detail, c.path);
        return Reply(out.empty() ? "none" : out);
    });
    commands_.on("capture save-settings", [] { return Reply("ok saved"); });  // The app saves each change at once.
    commands_.on("capture paste-picker", [this] { return picker_.is_open() ? (picker_.close(), Reply("ok closed")) : picker_.open() ? Reply("ok opened") : fail("empty"); });
    commands_.on("capture route-status", [this]() -> Task<Reply> {
        const bool open = (co_await router_.sessions()).has_value();
        co_return std::format("configured={} opencode={}", router_.state().configured(), open);
    });
    commands_.on("capture route-retries", [this] { return Reply(std::format("retries={}", router_.state().retries().size())); });
}

// The list has the number of lines of each meeting, so this reads all transcripts.
static Task<std::string> read_meetings(MeetingLibrary library, size_t limit) {
    co_await background();
    auto list = meeting_list(library, true, limit);
    co_await main_thread();
    co_return list;
}
void App::update_local_api() {
    local_api_.reset();
    if (!settings_->local_api_enabled) return;
    ApiSources sources{ commands_, history_, [this](size_t limit) { return read_meetings(meetings_.library(), limit); } };
    auto       api = LocalApi::start(data_path("local-api.json"), [sources = std::move(sources)](ApiRequest r) { return answer_api(std::move(r), sources); });
    if (api) local_api_.emplace(std::move(*api));
}

}  // namespace cex
