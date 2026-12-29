#include "app.hpp"

#include "../annotate/folder.hpp"

namespace cex {

App::App(Process & process, Commands & commands, AppOptions options)
    : process_(process), commands_(commands), options_(options),
      dictation_({ .settings           = settings_,
                   .history            = history_,
                   .microphone         = microphone_,
                   .speech             = speech_,
                   .cleanup            = cleanup_,
                   .models             = keeper_,
                   .sounds             = sounds_,
                   .other_audio        = other_audio_,
                   .host               = *keys_out_,
                   .paster             = paster_,
                   .screen             = screen_,
                   .activity           = [this] { return keys_in_.activity(); },
                   .microphone_access  = [this] { return permissions_[Permission::microphone]; },
                   .ask_for_microphone = [this] { permissions_.request(Permission::microphone); },
                   .away               = [this] { return presence_.away(); } }),
      files_(speech_, models_,
             { .load_model = [this] { files_model_ = keeper_.use(); },
               .options    = [this] { return keeper_.options(); } }),
      recording_(settings_, { .new_file      = [this](bool keep) { return keep ? captures_.store.new_file(CaptureKind::recording, "mp4") : captures_.store.temporary_recording(); },
                              .open_drawing  = [this](const RecordingTarget & t, Fn<void()> closed) { return movie_ink_.open(t.area, std::move(closed)); },
                              .close_drawing = [this] { movie_ink_.close(); } }),
      router_({ .folder = [this] { return captures_.store.root() + "/annotation-router"; }, .read = annotate::read_parcel }),
      meetings_(settings_, system_meeting_host(microphone_, speech_, [this] { meeting_model_ = keeper_.use(); }, [this] { return keeper_.options(); })),
      calls_(settings_, meetings_, { .calendar_allowed = [this] { return permissions_.granted(Permission::calendar); }, .sound_allowed = [this] { return permissions_.granted(Permission::system_audio); } }),
      hud_(settings_, [this] { return can_stream(models_, *settings_); }),
      picker_(history_, picker_hooks()),
      updater_(settings_, { .idle = [this] { return !busy() && captures_.phase() == Captures::Phase::idle && !meetings_.current() && !files_.working(); }, .quit = [this] { process_.quit(); } }),
      window_(settings_, editor_, main_actions()) {
    connect_voice();
    connect_shortcuts();
    connect_captures();
    connect_commands();
    add_pages();
    connect_guide();

    when(process_.reopened, [this] { open_window(); });
    when(process_.quitting, [this] { quit(); });
    when(permissions_.changed, [this](Permission p) {
        if (p == Permission::microphone) dictation_.open_microphone();
        if (p == Permission::accessibility || p == Permission::input_monitoring) start_shortcuts();
        if (p == Permission::calendar || p == Permission::system_audio) calls_.update();
        window_.refresh();
        guide_.refresh();
    });
    when(presence_.changed, [this] { dictation_.open_microphone(); });
    when(settings_.changed, [this](const Settings & before) {
        if (settings_->history_retention != before.history_retention) prune_history();
        if (settings_->app_icon != before.app_icon) show_in_dock(settings_->app_icon);
        if (settings_->local_api_enabled != before.local_api_enabled) update_local_api();
        update_dock_icon();
    });

    // The icon in the menu bar shows what the app does.
    when(dictation_.changed, [this](const DictationStatus &) { status_item_.refresh(); });
    when(recording_.changed, [this] { status_item_.refresh(); });
    when(annotate_.changed, [this] { status_item_.refresh(); });
    when(meetings_.changed, [this] { status_item_.refresh(); });
    when(calls_.changed, [this] { status_item_.refresh(); });

    prune_history();
    update_local_api();
    if (!options_.no_model) keeper_.start(), meetings_.recover();
    update_dock_icon();
    open_first_window();
}

// The app opens its window if the user must do something before the first dictation.
void App::open_first_window() {
    const bool first  = !settings_->first_launch_done && settings_->hotkey == Settings{}.hotkey && settings_->model_path.empty();
    const bool needed = first || !permissions_.granted(Permission::microphone) || !permissions_.granted(Permission::accessibility) || (!options_.no_model && !models_.selected());
    if (options_.hidden) return;
    if (!guide_.start(first) && (options_.open_settings || needed)) window_.open(Tab::general);
    if (first) (void)settings_.update([](Settings & s) { s.first_launch_done = true; });
}

// Deletes the dictations that are older than the user wants. The History page shows an error.
void App::prune_history() {
    pruned_ = Clock::now();
    if (const auto limit = cutoff(settings_->history_retention, now_ms())) (void)history_.remove_before(*limit);
}

// Without a Dock icon, macOS does not show the menus of the app. So the app has one while its window is open.
void App::update_dock_icon(bool opening) {
    const bool visible = opening || settings_->show_dock_icon || window_.tab() || guide_.is_open();
    if (visible && !process_.dock_icon()) {
        // macOS makes the icon a moment later, with the picture of the bundle, and it can lose what it gets before that. So it gets the picture again.
        show_in_dock(settings_->app_icon);
        dock_timer_ = Timer::once(500ms, [this] { show_in_dock(settings_->app_icon); }, 100ms);
    }
    process_.set_dock_icon(visible);
}

bool App::busy() const {
    return dictation_.busy() || again_.busy() || router_.delivering() || captures_.phase() == Captures::Phase::shooting || recording_.state() != RecordingSession::State::idle || annotate_.busy();
}

void App::quit() {
    if (std::exchange(quits_, true)) return;
    dictation_.stop(Clock::now());
    captures_.cancel();
    recording_.stop();
    annotate_.finish();
    quit_timer_ = Timer(20ms, [this] {
        if (busy()) return;
        quit_timer_.stop();
        updater_.finish();
        on_main([this] { ended(); });
    });
}

}  // namespace cex
