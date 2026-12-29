#include "hud.hpp"

#include "../audio/file.hpp"

namespace cex {

using hud::Controls;

namespace {

constexpr float kFirstFrame = 1 / 120.f, kPreview = 6.5f;  // Seconds.
constexpr auto  kStranded   = 1200ms;                      // The longest way out takes 350 ms.

struct NamedMaterial {
    std::string_view name;
    hud::Material    glass;
};
constexpr NamedMaterial kMaterials[] = { { "regular", { false, 0.22f } }, { "clear", { true, 0.12f } }, { "smoked", { true, 0.46f } }, { "pure", { false, 0 } }, { "crystal", { true, 0 } } };

}  // namespace

Hud::Hud(SettingsStore & settings, Fn<bool()> live_words, std::unique_ptr<hud::Host> host) : settings_(settings), live_words_(std::move(live_words)), host_(std::move(host)) {
    host_->frame = [this](double time) {
        const auto before = std::exchange(last_frame_, time);
        step(before ? float(std::clamp(time - *before, 0.0, 0.05)) : kFirstFrame);
    };
    host_->buttons         = [this](ui::Ui & ui) { buttons(ui); };
    host_->screens_changed = [this] {
        if (visible_) screen_.start(host_->screen_at(host_->pointer())), place(), step(0);
    };
    settings_changed_ = settings.changed.connect([this](const Settings &) { update(); });
}

void Hud::show(const DictationStatus & status) {
    using enum DictationStatus::Phase;
    const bool says = !status.message.empty() && status.message != status_.message;
    status_         = status;
    if (status.phase != idle) end_preview();
    update();
    if (says) host_->announce(status.message);
}

void Hud::level(const AudioBlock & block) {
    level_   = loudness_.step(block.rms, float(block.pcm.size()) / kSampleRate);
    silence_ = 0;
}

void Hud::tap(Cue cue) {
    if (!settings_->haptics) return;
    if (cue == Cue::start) host_->tap(hud::Haptic::alignment);
    if (cue == Cue::done) host_->tap(hud::Haptic::level_change);
    if (cue == Cue::error) host_->tap(hud::Haptic::generic);
}

void Hud::preview(hud::Mode mode) {
    if (mode == hud::Mode::hidden) return end_preview(), update();
    preview_ = mode, preview_left_ = kPreview;
    update();
    preview_changed();
}
void Hud::end_preview() {
    if (preview_ == hud::Mode::hidden) return;
    preview_ = hud::Mode::hidden, preview_left_ = 0;
    preview_changed();
}

bool Hud::material(std::string_view name) {
    const auto found = std::ranges::find(kMaterials, name, &NamedMaterial::name);
    if (found == std::end(kMaterials)) return false;
    material_ = found->glass;
    return true;
}

Task<Result<>> Hud::load_shaders(std::string path) {
    const auto last = shader_load_.emplace().weak();  // The next load ends it, and also the end of the HUD.
    co_await background();
    auto renderer = hud::Renderer::make(path);
    co_await main_thread();
    if (last.expired()) co_return fail("a newer load of the shaders replaced this one");
    if (!renderer) co_return std::unexpected(renderer.error());
    host_->use(std::move(*renderer), std::move(path));
    co_return {};
}

// A preview shows also without a visible HUD, and an error or a question always does.
hud::Mode Hud::mode() const {
    using enum DictationStatus::Phase;
    if (status_.phase == error) return hud::Mode::error;
    if (status_.phase == idle) return preview_;
    if (!settings_->hud_visible && status_.message.empty()) return hud::Mode::hidden;
    return status_.phase == listening ? hud::Mode::listening : hud::Mode::processing;
}

Controls::Recording Hud::recording() const {
    if (status_.phase != DictationStatus::Phase::listening) return Controls::Recording::none;
    if (!status_.hands_free) return Controls::Recording::held;
    return settings_->hotkey.holds() ? Controls::Recording::hands_free : Controls::Recording::toggled;
}

void Hud::update() {
    const hud::Mode now = mode();
    if (now == hud::Mode::hidden) {  // The pill leaves with the look that it has. A display that sleeps sends no frames for this.
        if (visible_ && !stranded_) stranded_ = Timer::once(kStranded, [this] { pill_ = {}, hide(); });
        return;
    }
    stranded_.stop();
    const bool streams = live_words_();
    pill_.look         = hud::Look::of(*settings_, settings_->live_preview.value_or(streams) && (streams || previews()));

    const bool reveals = !std::exchange(visible_, true);
    if (reveals) free_later_.stop(), last_frame_.reset(), screen_.start(host_->screen_at(host_->pointer()));
    else if (place_ == target()) return;  // The next frame shows the change.
    place();
    step(reveals ? kFirstFrame : 0);
    if (reveals) host_->show();
}

hud::Place Hud::target() const {
    const Settings & s = *settings_;
    return hud::place(s.anchor, screen_.now(), float(s.hud_height), s.labs_hud_height ? float(s.labs_hud_bottom_gap) : hud::kGap);
}
void Hud::place() {
    place_ = target();
    host_->place(place_.window, screen_.now().scale);
}

void Hud::step(float dt) {
    if (previews() && (preview_left_ -= dt) <= 0) end_preview(), update();
    silence_ += dt;
    const ui::Point pointer = host_->pointer();
    if (screen_.step(pointer, dt, [this](ui::Point p) { return host_->screen_at(p); })) pill_.controls.reset(), place();

    const bool          heard = silence_ < 0.2f;
    hud::Indicator::Now now{ .mode = mode(), .level = heard ? level_ : 0, .text = status_.live_text, .message = status_.message, .recording = recording() };
    now.pointer = { pointer.x - place_.window.x, pointer.y - place_.window.y };
    if (previews()) {
        const float time = kPreview - preview_left_;
        now.text         = hud::demo_words(time + 0.85f);
        if (!heard) now.level = hud::demo_voice(time + 0.35f);
    }
    const bool shows = pill_.step(dt, now, place_.pill(pill_.look.height), place_.at_bottom);
    const bool over  = shows && now.recording != Controls::Recording::none && pill_.controls.at(now.pointer) != Controls::Button::none;
    if (over != has_pointer_) host_->take_clicks(has_pointer_ = over);
    if (!shows) return hide();
    host_->draw(pill_, pill_.shows_words() ? hud::Material{ .tint = 0.44f } : material_);
}

void Hud::hide() {
    visible_ = false;
    stranded_.stop();
    if (std::exchange(has_pointer_, false)) host_->take_clicks(false);
    host_->hide();
    free_later_ = Timer::once(1min, [this] { host_->free(); }, 10s);
}

void Hud::buttons(ui::Ui & ui) {
    if (recording() == Controls::Recording::none) return;
    Controls & c     = pill_.controls;
    const bool ready = c.ready();
    if (ui.touch(c.area(Controls::Button::cancel), { .label = "Cancel", .enabled = ready }).clicked) return cancel();
    if (c.right() == Controls::Button::finish) {
        if (ui.touch(c.area(Controls::Button::finish), { .label = "Finish", .enabled = ready }).clicked) finish();
        return;
    }
    // This button acts when it goes down: the user releases the key of the dictation soon after.
    if (const ui::Touch t = ui.touch(c.area(Controls::Button::lock), { .label = "Continue without the key" }); t.clicked || (t.press && ui.event().kind == ui::Event::Kind::down)) {
        c.lock();
        if (settings_->haptics) host_->tap(hud::Haptic::generic);
        lock();
    }
}

}  // namespace cex
