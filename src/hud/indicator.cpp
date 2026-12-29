#include "indicator.hpp"

#include "../base/text.hpp"
#include "../ui/window.hpp"
#include "waveform.hpp"

namespace cex::hud {
namespace {

// The words leave with a small, even motion. The motion of the waveform would press a long line together.
Size leaving(Size pill, const Pose & pose) {
    const float k = std::max(clamp01((1 - pose.sy) / 0.24f), 1 - pose.alpha);
    if (pill.w <= Words::kHeight + 1) return { pill.w * (1 - 0.14f * k), pill.h * (1 - 0.14f * k) };
    return { pill.w - 2 * k * std::min(0.02f * pill.w, 7.f), pill.h * (1 - 0.06f * k) };
}

}  // namespace

Look Look::of(const Settings & s, bool words) {
    const HudMotion motion = ui::reduce_motion() ? HudMotion::quiet : s.hud_motion;
    return { .scope = s.scope, .motion = motion, .rim = s.live_words_rim, .height = float(s.hud_height), .max_width = float(s.live_words_max_width), .words = words };
}

void Indicator::clear() {
    words_.clear(), controls.reset(), message_.clear();
    caption_ = saying_ = 0;
}

bool Indicator::step(float dt, const Now & now, Point center, bool message_above) {
    if (now.mode != Mode::hidden) {
        if (scope_.state().mode == Mode::hidden) clear(), rim_.launch();
        shows_words_ = look.words && now.mode != Mode::error;
        if (!now.message.empty()) message_ = one_line(now.message, 48);
    }
    scope_.preset = look.motion, scope_.height = look.height;
    const bool  moves = scope_.step(dt, now.mode, now.level, !shows_words_);
    const auto & state = scope_.state();
    pose_ = scope_.pose();
    rim_.step(dt, now.mode == Mode::listening ? now.level : 0, state, words_.shows() && caption_ > 0.05f);

    if (shows_words_ && !now.text.empty()) words_.set(now.text);
    else if (now.mode == Mode::listening && words_.shows()) words_.fold(words_.width(look.max_width));
    // The words of a pill that leaves stay as they are. Only a pill that leaves a light behind takes them away before.
    if (now.mode != Mode::hidden || pose_.afterglow > 0.004f) {
        const bool shows = now.mode != Mode::hidden;
        caption_         = chase(caption_, shows && shows_words_ && !words_.empty(), 0.040f, 0.055f, dt);
        saying_          = chase(saying_, shows && !now.message.empty(), 0.040f, 0.055f, dt);
    }
    words_.step(dt);

    message_above_ = message_above;
    center_        = { center.x, center.y + (message_above ? pose_.dy : -pose_.dy) };
    Size body{ state.width * pose_.sx, look.height * pose_.sy };
    if (shows_words_) {
        body = { words_.width(look.max_width), Words::kHeight };
        if (now.mode == Mode::hidden) body = leaving(body, pose_);
        else if (now.mode != Mode::listening) body = { body.w * pose_.sx, body.h * pose_.sy };
    }
    body_ = Rect{ center_.x, center_.y, 0, 0 }.centered(body);
    controls.step(dt, body_, shows_words_, now.recording, now.pointer);
    if (!moves) clear();
    return moves;
}

void Indicator::draw(Sketch & s, bool on_glass) const {
    Pose pose  = pose_;
    pose.alpha = glass_alpha();
    if (shows_words_) {
        const float before = std::exchange(s.alpha, s.alpha * pose.alpha);
        if (!on_glass) s.pill(pill(), fade(kSmoke, 0.94f), {}, { .blur = 10, .dy = 3, .alpha = 0.42f });
        s.rim(pill(), look.rim, rim_.glow(body_.size(), scope_.state()), controls.glow());
        words_.draw(s, controls.open() ? controls.lane(body_) : body_, caption_, controls.wing() / Controls::kWing);
        controls.draw(s);
        draw_message(s);
        s.alpha = before;
        return;
    }
    draw_waveform(s, scope_, pose, center_, { .scope = look.scope, .extra = 2 * controls.wing(), .on_glass = on_glass });
    if (on_glass) s.edge(pill(), rim_.voice());
    if (controls.open()) s.buttons(pill(), controls.glow()), controls.draw(s);
    draw_message(s);
}

void Indicator::draw_message(Sketch & s) const {
    if (saying_ <= 0.01f || message_.empty()) return;
    constexpr ui::Font kFont{ .size = ui::size::sub };
    const float        error = scope_.state().error, width = std::clamp(48 + ui::text_width(message_, kFont), 68.f, 2 * center_.x - 24);
    const float        away  = (shows_words_ ? Words::kHeight : look.height) / 2 + 24 - 5 * (1 - saying_);
    const Rect         r     = Rect{ center_.x, center_.y + (message_above_ ? -away : away), 0, 0 }.centered({ width, 28 });
    const float        before = std::exchange(s.alpha, s.alpha * saying_);
    s.pill(r, kSmoke, { .ink = mix(ink(0x282828), ink(0xff7060, 0.42f), error), .width = 0.75f }, { .blur = 10, .dy = 3, .alpha = 0.34f });
    s.text(r.inset(14, 0), message_, kFont, mix(kLabel, kCoralCore, error), ui::Align::center);
    s.alpha = before;
}

}  // namespace cex::hud
