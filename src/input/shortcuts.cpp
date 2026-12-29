#include "shortcuts.hpp"

#include <algorithm>

namespace cex {
namespace {
constexpr auto    kHold      = 200ms;
constexpr auto    kCapsLock  = 120ms;  // The key bounces.
constexpr auto    kCapsEcho  = 250ms;  // macOS reports our own change of the light in this time.
constexpr auto    kMiddle    = 500ms;
constexpr auto    kAllKeysUp = 100ms;
constexpr KeyCode kMiddleButton = 2;
}  // namespace

using Action = Matcher::Action;
using enum KeyEvent::Kind;

Shortcuts::Shortcuts(KeySource & source, DictationControl & dictation) : source_(source), dictation_(dictation), on_take_(dictation.take_changed.connect([this] { update(); })) {}

KeySource::Access Shortcuts::start() {
    const auto access = source_.start([this](const KeyEvent & e) { handle(e); });
    update();
    return access;
}
void Shortcuts::configure(const Config & config) {
    if (std::exchange(config_, config) != config) reset_matchers();
    update();
}
Subscription Shortcuts::add(Shortcut shortcut) {
    auto s = std::make_shared<Shortcut>(std::move(shortcut));
    std::erase_if(shortcuts_, [](const auto & old) { return old.expired(); });
    shortcuts_.push_back(s);
    update();
    return Subscription(std::move(s));
}
void Shortcuts::reset_matchers() { matchers_.set(config_.dictation, { .cancels = config_.cancel.escape, .any_phase = config_.cancel_any_phase }); }

// Tells the event tap which keys matter now.
void Shortcuts::update() {
    const Take take = dictation_.take();
    if (!take.active()) matchers_.end();
    KeyFilter  f{ .all = down_.has_value() || recorder_.active() || state_ == State::resuming };
    const bool on = state_ == State::on && !recorder_.active();
    for (const auto & weak : shortcuts_)
        if (const auto s = weak.lock(); s && (on || (s->in_use && s->in_use())))
            if (const auto keys = s->keys()) f.shortcuts.push_back(*keys);
    // Without this, the microphone key opens the dictation of macOS in the middle of the recording.
    if (recorder_.active()) f.shortcuts.push_back({ .key = key::microphone });
    if (on) {
        f.all |= take.active() || take.return_waits || matchers_.held();
        f.shortcuts.append_range(config_.dictation);
        if (take.active() && config_.cancel.custom) f.shortcuts.push_back(*config_.cancel.custom);
        f.escape_from   = take.return_waits ? Clock::time_point() : matchers_.owner().escape_from(take);
        f.caps_lock     = config_.caps_lock;
        f.middle_button = config_.middle_button;
    }
    source_.set_filter(f);
}

void Shortcuts::handle(const KeyEvent & e) {
    const Defer done([this] { update(); });
    seen(e);
    const bool  pointer = e.kind >= pointer_down, on = state_ == State::on && !recorder_.active();
    if (!pointer && e.key == key::caps_lock) return on ? on_caps_lock(e) : void();
    if (pointer && e.key == kMiddleButton && config_.middle_button) {
        // Only a long press without a movement. A click belongs to the other app.
        middle_ = on && e.kind == pointer_down ? Timer::once(kMiddle, [this] { toggle(Clock::now()); }) : Timer();
        return;
    }
    if (e.kind == down || e.kind == pointer_down) dictation_.typed();
    if (pointer && pointer_on_hud && pointer_on_hud()) return;
    if (recorder_.active()) return step_recorder(e);
    if (follow(e) || find(e, true)) return;
    if (state_ == State::resuming) return wait_for_release();
    if (!on) return;

    const Take take = dictation_.take();
    if (take.active() && config_.cancel.custom && config_.cancel.custom->completes(e)) return take.asks ? dictation_.ask_to_cancel() : (matchers_.interrupt(e.mods), dictation_.cancel());
    if (find(e, false)) return;
    if (e.kind == pointer_click && (take.listening() || take.phase == Take::Phase::tail)) return on_click(e);
    run(matchers_.step(e, take), e);
}

void Shortcuts::run(Action action, const KeyEvent & e) {
    const Binding & keys = dictation_keys();
    switch (action) {
        case Action::none: return;
        case Action::stop: return dictation_.stop(e.time);
        case Action::cancel: return dictation_.cancel();
        case Action::ask: return dictation_.ask_to_cancel();
        case Action::keep: return dictation_.keep_recording();
        case Action::start:
        case Action::start_hands_free:
            if (keys.only_option() && option_in_use && option_in_use()) return matchers_.interrupt(e.mods);
            dictation_.start(action == Action::start_hands_free, e.time);
            // Some apps move the focus to their menu after a press of ⌥ alone.
            if (keys.only_option() && keys.holds()) source_.break_chord(e.mods);
    }
}

// --- Shortcuts of other features ------------------------------------------------------------------------------

// A dictation comes first. But a hold that began with ⌥ gives way when it becomes ⌥⇧V.
bool Shortcuts::may_start(Mods held) const {
    const Take      take = dictation_.take();
    const Binding & keys = dictation_keys();
    if (!take.active()) return true;
    if (!take.finishing() && matchers_.owner().holding(take)) return true;
    // The ⇧ came so late that it stopped the recording.
    return !take.listening() && !take.hands_free && !keys.key && keys.holds() && keys.still_down(held) && !(take.finishing() && take.heard);
}

bool Shortcuts::find(const KeyEvent & e, bool only_in_use) {
    if (e.kind != down) return false;
    for (const auto & weak : shortcuts_) {
        auto       s    = weak.lock();
        const auto keys = s ? s->keys() : std::nullopt;
        if (!keys || !keys->completes(e) || (only_in_use && !(s->in_use && s->in_use()))) continue;
        if (only_in_use || s->during_dictation || may_start(e.mods)) press(std::move(s), *keys, e);
        return true;
    }
    return false;
}

void Shortcuts::press(std::shared_ptr<Shortcut> s, const Binding & keys, const KeyEvent & e) {
    const Take take = dictation_.take();
    // The dictation ends if the shortcut needs it to, or if both begin with the same modifiers.
    const bool shares = keys.mods() & dictation_keys().mods();
    const bool ends   = s->during_dictation ? shares && !take.finishing() && matchers_.owner().holding(take) : may_start(e.mods);
    matchers_.interrupt(e.mods, ends && !s->during_dictation ? std::nullopt : std::optional(keys.mods()));
    if (ends && take.active()) take.resumed ? dictation_.stop(e.time) : dictation_.cancel();

    down_ = Down{ s, keys, e.time, {} };
    if (s->tapped || s->held)
        down_->hold = Timer::once(kHold, [this] {
            const auto now = down_->shortcut;
            down_->hold.stop();
            if (now->held) now->held();
        });
    if (s->pressed) s->pressed();
}

// The keys of a shortcut are down. Returns true for the events of its own key.
bool Shortcuts::follow(const KeyEvent & e) {
    if (!down_) return false;
    const Binding & keys = down_->keys;
    const bool      own  = e.key == *keys.key && (e.kind == down || e.kind == up);
    const bool      ends = (own && e.kind == up) || (e.kind == modifiers && !keys.still_down(e.mods));
    if (ends) {
        const auto d = *std::exchange(down_, {});
        const auto & s = *d.shortcut;
        if (d.hold)
            if (const auto & f = e.time - d.since < kHold ? s.tapped : s.held) f();
        if (s.released) s.released();
    } else if (!own && (e.kind == down || e.kind == pointer_down || (e.kind == modifiers && !keys.matches(e.mods)))) {
        down_->hold.stop();  // The user does something else: no tap and no hold.
    }
    return own;
}

// --- The mouse and Caps Lock ----------------------------------------------------------------------------------

// A click can select the text field for the dictation. Only a click on something else means another shortcut, such as a ⌥-click.
void Shortcuts::on_click(const KeyEvent & e) {
    const Take take   = dictation_.take();
    auto       probe  = matchers_.owner();
    const bool cancels = !take.heard && probe.step(e, take) == Action::cancel;
    if (!cancels) return dictation_.clicked({});
    dictation_.clicked([this, e, press = matchers_.owner().pressed_at(), w = alive_.weak()] {
        if (w.expired() || matchers_.owner().pressed_at() != press || dictation_.take().heard) return;
        run(matchers_.step(e, dictation_.take()), e);
        update();
    });
}

bool Shortcuts::toggle(Clock::time_point t) {
    const Take take = dictation_.take();
    if (!take.active() || take.finishing()) return dictation_.start(true, t), true;
    if (!take.hands_free || matchers_.held()) return false;
    return dictation_.stop(t), true;
}

// The light goes on and off with each press, so both are a press. The app switches the light off, so that the user never types capitals.
void Shortcuts::on_caps_lock(const KeyEvent & e) {
    const bool light = e.kind == down, echo = e.time <= std::exchange(caps_off_, {}) + kCapsEcho;
    if (!light && echo) return;
    if (light) {
        if (source_.switch_caps_lock_off()) caps_off_ = e.time;
        else failed("Could not reset Caps Lock state");
    }
    if (e.time >= caps_toggled_ + kCapsLock && toggle(e.time)) caps_toggled_ = e.time;
}

// --- Pause and recorder ---------------------------------------------------------------------------------------

void Shortcuts::toggle_pause() {
    if (state_ == State::resuming) return;
    middle_.stop();
    down_.reset();
    if (state_ == State::paused) {
        state_ = State::resuming;
        wait_for_release();
    } else {
        state_ = State::paused;
        if (dictation_.take().active()) dictation_.cancel();
        dictation_.typed();
    }
    update();
    changed();
}
// The shortcuts work again after a moment without keys, so the keys of now do not start anything.
void Shortcuts::wait_for_release() {
    if (!source_.all_keys_up()) return resume_.stop();
    resume_ = Timer::once(kAllKeysUp, [this] {
        if (!source_.all_keys_up()) return;  // The release of the key calls this function again.
        state_ = State::on;
        reset_matchers();
        update();
        changed();
    });
}

void Shortcuts::record(Press press, Fn<void(ShortcutRecorder::Done)> done) {
    // The recorder gets the release of the keys, so a hold would never end.
    if (const Take take = dictation_.take(); take.listening() && !take.hands_free) dictation_.cancel();
    middle_.stop();
    recorder_.begin(press);
    recorded_ = std::move(done);
    update();
    changed();
}
void Shortcuts::stop_recording() {
    recorder_.cancel();
    reset_matchers();
    update();
    changed();
}
void Shortcuts::step_recorder(const KeyEvent & e) {
    const Mods before = recorder_.held();
    const auto done   = recorder_.step(e);
    if (done) {
        reset_matchers();
        matchers_.interrupt(e.mods);
        if (const auto f = std::exchange(recorded_, {})) f(*done);
    }
    if (done || recorder_.held() != before) changed();
}

}  // namespace cex
