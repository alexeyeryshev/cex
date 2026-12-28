#include "session.hpp"

namespace cex {

using rec::Track;

RecordingSession::RecordingSession(const SettingsStore & settings, RecordingHooks hooks, RecorderSystem system, bool windows)
    : settings_(settings), hooks_(std::move(hooks)), recorder_(std::move(system)), hud_(controls_, windows) {
    hud_.elapsed = [this] { return recorder_.elapsed(); };
    hud_.level   = [this](Track t) { return recorder_.level(t); };
    camera_.shown = [this] { recorder_.show_windows(); };
    camera_.lost  = [this] { controls_.camera = false, hud_.refresh(); };
    subscriptions_.push_back(hud_.stop.connect([this] { stop(); }));
    subscriptions_.push_back(hud_.discard.connect([this] { cancel(); }));
    subscriptions_.push_back(hud_.changed.connect([this] { apply(); }));
    subscriptions_.push_back(recorder_.changed.connect([this] { follow(); }));
    subscriptions_.push_back(recorder_.failed.connect([this](const std::string & why) { failed(why); }));
    subscriptions_.push_back(recorder_.finished.connect([this](const std::string & path) { saved({ path }); }));
}

RecordingControls & RecordingSession::prepare() {
    if (recorder_.active()) return controls_;
    return controls_ = { .options   = { .frame_rate     = settings_->capture_frame_rate,
                                        .max_height     = settings_->capture_max_resolution,
                                        .codec          = settings_->capture_record_codec,
                                        .scale_1x       = settings_->capture_scale_1x,
                                        .system_audio   = settings_->capture_record_sys_audio,
                                        .microphone     = settings_->capture_record_mic,
                                        .microphone_uid = settings_->mic_uid },
                         .no_camera = !CameraPicture::available() };
}

bool RecordingSession::start(const RecordingTarget & target, bool microphone, bool system_audio) {
    if (recorder_.active()) return false;
    RecordingOptions & o = prepare().options;
    o.microphone         = microphone;
    o.system_audio       = system_audio;
    return record(target);
}

bool RecordingSession::record(const RecordingTarget & target) {
    if (recorder_.active()) return false;
    const bool keep = settings_->capture_record_save_file;
    if (!keep && !settings_->capture_record_copy_file && !settings_->capture_quick_access) return failed("Enable Save, Copy, or Quick Access to record screen."), false;
    const auto path = hooks_.new_file(keep);
    if (!path) return failed(path.error().message), false;
    target_ = target;
    // A sound without a track cannot start later.
    controls_.no_microphone   = !controls_.options.microphone;
    controls_.no_system_audio = !controls_.options.system_audio;
    recorder_.start(target, controls_.options, *path);
    apply();
    return true;
}

void RecordingSession::follow() {
    using enum ScreenRecorder::State;
    using Show = RecordingHud::Show;
    if (state() == stopping || state() == idle) controls_.camera = controls_.drawing = false;
    apply();  // The user can press a control before the movie exists.
    hud_.show(state() == idle ? Show::nothing : state() == stopping ? Show::processing : Show::live, target_.display);
    changed();
}

// The controls changed.
void RecordingSession::apply() {
    recorder_.mute(Track::microphone, !controls_.options.microphone);
    recorder_.mute(Track::system, !controls_.options.system_audio);
    recorder_.set_layers(controls_.options.clicks, controls_.options.shortcuts);
    if (!controls_.camera) camera_.hide();
    else controls_.camera = camera_.show(controls_.frame, controls_.camera_id);  // False until the user allows the camera.
    if (controls_.drawing != draws_) {
        if (draws_) hooks_.close_drawing();
        else controls_.drawing = hooks_.open_drawing && hooks_.open_drawing(target_, [this, alive = alive_.weak()] {
            if (!alive.expired()) controls_.drawing = draws_ = false, hud_.refresh();
        });
        draws_ = controls_.drawing;
        if (draws_) recorder_.show_windows();
    }
    hud_.refresh();
}

}  // namespace cex
