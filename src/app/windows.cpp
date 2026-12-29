// The main window, its pages, and the first-run guide.
#include "app.hpp"

#include "../capture/pane.hpp"
#include "../history/history.hpp"
#include "../labs/labs.hpp"
#include "../meetings_ui/meetings_pane.hpp"
#include "../modes/modes.hpp"
#include "../vocabulary/vocabulary.hpp"

namespace cex {

MainActions App::main_actions() {
    const auto capture = [this](CaptureMode mode) { return [this, mode] { captures_.start(mode); }; };
    return { .version           = app_version(),
             .transcribe        = [this](const std::vector<std::string> & paths) { files_.add(paths); },
             .open_url          = [](std::string_view url) { open_url(std::string(url)); },
             .capture_area      = capture(CaptureMode::area),
             .capture_window    = capture(CaptureMode::window),
             .record_screen     = capture(CaptureMode::record),
             .copy_text         = capture(CaptureMode::text),
             .annotate          = [this] { captures_.hooks.annotate(); },
             .open_paste_picker = [this] { picker_.open(); },
             .import_hex        = [this] { start([](App & app) -> Task<> { co_await app.import_from_hex(); }(*this)); },
             .can_import        = [] { return !hex_folders().empty(); } };
}

void App::add_pages() {
    const auto import = [this](std::function<void(const std::string & note)> done) {
        start([](App & app, auto done) -> Task<> { done(co_await app.import_from_hex()); }(*this, std::move(done)));
    };
    const auto granted = [this](Permission p) { return permissions_.granted(p); };
    const auto allow   = [this](Permission p) { permissions_.request(p); };
    const auto watch   = [this] { return permissions_.watch(); };
    const auto inputs  = [this] { return microphone_.inputs(); };

    const auto uses_model = [this](const std::string & path) {
        const auto has = [&](const Speech * s) { return s && (s->model().path == path || s->next().path == path); };
        return has(&speech_) || has(keeper_.live(true));  // The second one writes the live words.
    };

    window_.add(Tab::general, [=, this] {
        return std::make_unique<GeneralPane>(settings_, models_, editor_,
                                             GeneralActions{ .granted       = granted,
                                                             .allow         = allow,
                                                             .watch         = watch,
                                                             .control       = ControlList::of_macos(),
                                                             .hex           = [] { return running_app(std::array<std::string_view, 3>{ "anomaly.hex", "com.kitlangton.Hex", "com.kitlangton.hex2" }); },
                                                             .speech        = [this] { return keeper_.resting() ? Speech::State::ready : speech_.state(); },
                                                             .uses_model    = uses_model,
                                                             .cleanup_ready = [this] { return cleanup_.ready(); },
                                                             .microphones   = inputs,
                                                             .listen        = [this](std::function<void(float)> f) { return watch_level([f = std::move(f)](const AudioBlock & b) { f(b.peak); }); },
                                                             .preview       = [this](Sound s) { sounds_.preview(s); },
                                                             .update        = [this] { return labels(updater_.state()); },
                                                             .press_update  = [this] { updater_.press(); },
                                                             .run_setup     = [this] { guide_.open(true); },
                                                             .can_import    = [] { return !hex_folders().empty(); },
                                                             .import_hex    = import });
    });
    window_.add(Tab::appearance, [this] { return std::make_unique<AppearancePane>(settings_, models_, hud_, [this](auto f) { return watch_level(std::move(f)); }); });
    window_.add(Tab::vocabulary, [this] { return std::make_unique<VocabularyPane>(settings_, VocabularyServices{ .import_hex = [this] { return import_from_hex(); } }); });
    window_.add(Tab::history, [=, this] {
        return std::make_unique<HistoryPane>(history_, settings_, files_, player_,
                                             HistoryActions{ .transcribe        = [this](int64_t id, auto done) { start(transcribe_again(id, std::move(done))); },
                                                             .correction        = [this] { return correction_; },
                                                             .forget_correction = [this] { correction_.reset(); },
                                                             .can_import        = [] { return !hex_folders().empty(); },
                                                             .import_hex        = import });
    });
    window_.add(Tab::meetings, [=, this] { return std::make_unique<MeetingsPane>(settings_, meetings_, calls_, MeetingsActions{ .granted = granted, .allow = allow, .watch = watch }); });
    window_.add(Tab::captures, [this] {
        auto pane        = std::make_unique<CapturesPane>(captures_, editor_);
        pane->above_list = [this](ui::Column & c) { router_picker_.draw(c); };
        return pane;
    });
    window_.add(Tab::modes, [this] { return std::make_unique<ModesPane>(settings_); });
    window_.add(Tab::labs, [this] { return std::make_unique<LabsPane>(settings_); });

    when(window_.opening, [this] {
        update_dock_icon(true);
        models_.refresh();
    });
    when(window_.closed, [this] {
        player_.stop();
        editor_.stop();
        update_dock_icon();
    });
    when(updater_.changed, [this] { window_.refresh(); });
    when(updater_.note, [this](const std::string & text) { window_.say(text); });
    when(calls_.opened, [this](const std::string & id) { open_window(Tab::meetings, id); });
}

void App::open_window(std::optional<Tab> tab, std::string_view row) {
    if (!guide_.start(false)) window_.open(tab, row);
}

Speech::State App::chosen_model() const {
    if (keeper_.resting()) return Speech::State::ready;
    return speech_.error().empty() ? speech_.state() : Speech::State::failed;
}

void App::connect_guide() {
    when(guide_.opened, [this] {
        window_.close();
        update_dock_icon(true);
    });
    when(guide_.closed, [this](bool settings) {
        if (settings) window_.open(Tab::general);
        update_dock_icon();
    });

    // The user practises with real dictations.
    when(dictation_.changed, [this](const DictationStatus & s) { guide_.show(s); });
    when(dictation_.audio, [this](const AudioBlock & b) { guide_.level(b); });
    when(dictation_.finished, [this](const DictationResult & r) { guide_.end(r); });
    dictation_.take_text = [this](const std::string & text) { return guide_.take_text(text); };
}

Task<std::string> App::import_from_hex() {
    const auto keep = alive_.weak();
    co_await background();
    const HexData data = read_hex(hex_folders());
    co_await main_thread();
    if (keep.expired()) co_return "";
    const auto done = import_hex(data, settings_, history_, [this] { return captures_.store.root(); });
    co_return done ? done->note() : done.error().message;
}

}  // namespace cex
