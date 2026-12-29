// The icon in the menu bar and its menu.
#include "app.hpp"

#include "../capture/preview.hpp"
#include "../history/history.hpp"

namespace cex {

Activity App::activity() const {
    using State = RecordingSession::State;
    const State state = recording_.state();
    Activity    a{ .dictation = Activity::Dictation(dictation_.status().phase), .busy_meeting = meetings_.current() != nullptr, .call = calls_.offer() != nullptr, .warning = text_of(calls_.silence()) };
    if (state == State::recording || state == State::paused) a.movie = recording_.elapsed();
    if (annotate_.phase() == Annotate::Phase::recording) a.movie = std::chrono::milliseconds(annotate_.elapsed());
    if (meetings_.recording()) a.meeting = std::chrono::milliseconds(now_ms() - meetings_.current()->created_at_ms);
    return a;
}

// The user opens the menu.
MenuState App::menu_state() {
    const Model * const model  = models_.selected();
    const auto          speech = keeper_.resting() ? Speech::State::ready : speech_.state();
    const UpdateLabels  update = labels(updater_.state());
    MenuState           m{ .paused          = shortcuts_.paused(),
                           .secure_input    = keys_out_->secure_input(),
                           .starts_at_login = starts_at_login(),
                           .model           = speech == Speech::State::ready ? MenuState::Model::ready : speech == Speech::State::loading ? MenuState::Model::loading : MenuState::Model::failed,
                           .last            = dictation_.last_text(),
                           .update          = update.menu,
                           .can_update      = !update.button.empty() };
    for (const Model & i : models_.installed()) m.models.push_back({ i.path, i.name, &i == model });
    for (const InputDevice & d : microphone_.inputs().devices) m.microphones.push_back({ d.uid, d.name, d.uid == settings_->mic_uid });
    if (const auto history = history_.open())
        history->search("", [&](const Entry & e) {
            if (!trim(e.text).empty()) m.transcripts.emplace_back(e.text);
            return m.transcripts.size() < 5;
        });
    for (const CalendarEvent & e : calls_.upcoming()) m.events.push_back({ e.title, start_label(e.start_ms, now_ms()), e.link });
    for (const Capture & c : captures_.store.list() | std::views::take(3)) m.captures.push_back({ c.path, c.detail, c.modified_ms, c.kind == CaptureKind::recording });
    return m;
}

MenuActions App::menu_actions() {
    const auto capture = [this](CaptureMode mode) { return [this, mode] { captures_.start(mode); }; };
    const auto kind    = [](bool movie) { return movie ? CaptureKind::recording : CaptureKind::screenshot; };
    return { .open             = [this](Tab tab) { open_window(tab); },
             .toggle_dictation = [this] { dictation_.toggle(); },
             .transcribe_file  = [this] { files_.add(choose_files(audio_panel())); },
             .paste_last       = [this] { picker_.paste_latest(); },
             .open_picker      = [this] { picker_.open(); },
             .toggle_pause     = [this] { editor_.toggle_pause(); },
             .press_update     = [this] { updater_.press(); },
             .quit             = [this] { process_.quit(); },
             .record_meeting   = [this] {
                 if (!calls_.record()) open_window(Tab::meetings);
             },
             .stop_meeting     = [this] { (void)meetings_.stop(); },
             .copy_meeting     = [this] { start(calls_.copy_last()); },
             .stop_movie       = [this] { (void)(annotate_.finish() || recording_.stop()); },
             .capture_area     = capture(CaptureMode::area),
             .capture_window   = capture(CaptureMode::window),
             .capture_screen   = capture(CaptureMode::screen),
             .copy_text        = capture(CaptureMode::text),
             .record_screen    = capture(CaptureMode::record),
             .annotate         = [this] { captures_.hooks.annotate(); },
             .select_model     = [this](const std::string & path) {
                 if (const Model * m = models_.find(path)) models_.select(*m);
             },
             .open_capture    = [this](const std::string & path) { captures_.open(path); },
             .copy_capture    = [this](const std::string & path) { captures_.copy(path); },
             .pin_capture     = [this](const std::string & path) { captures_.pin(path); },
             .restore_capture = [this, kind](const std::string & path) { captures_.thumbnails().push({ path, kind(path.ends_with(".mp4") || path.ends_with(".mov")) }); },
             .open_folder     = [this, kind](bool movies) {
                 const auto folder = captures_.store.folder(kind(movies));
                 if (make_folders(folder)) open_file(folder);
             },
             .picture = [kind](const MenuState::Capture & c, auto done) {
                 start([](std::string path, CaptureKind k, auto done) -> Task<> { done((co_await load_capture_preview(std::move(path), k, 72)).picture); }(c.path, kind(c.movie), std::move(done)));
             } };
}

}  // namespace cex
