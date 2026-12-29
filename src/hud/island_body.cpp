#include "island_body.hpp"

namespace cex::hud {
namespace {

constexpr Swing kEnter = swing(0.36f, 0.22f), kLeave = swing(0.24f), kShrink = swing(0.36f), kSink = swing(0.20f);
constexpr float kDropWidth = 52, kDropHeight = 40, kDropRound = 56, kHold = 0.07f;

}  // namespace

void IslandBody::enter(ui::Size to) {
    width  = { std::max(std::min(to.h, 2 * kIslandRound), 0.22f * to.w) };
    height = { to.h };
    scale  = { 0.86f }, rise = { -12 }, alpha = round = {};
    leaves_ = false;
}
void IslandBody::leave() {
    if (!std::exchange(leaves_, true)) hold_ = kHold;
}

bool IslandBody::step(ui::Size to, float dt) {
    if (still) {
        width = { to.w }, height = { to.h }, scale = { 1 }, rise = round = {};
        return alpha.step(!leaves_, kFade, dt, 0.004f);
    }
    // The height of a drop goes first, so an open list is a pill before it is small.
    if (leaves_) to = { std::max(std::min(to.w, kDropWidth), low), std::max(std::min(to.h, kDropHeight), low) };
    bool moves = width.step(to.w, leaves_ ? kShrink : folds && to.w < width.value ? kFold : kWalls, dt, 0.04f);
    moves |= height.step(to.h, leaves_ ? kSink : to.h < height.value ? kFold : kWalls, dt, 0.04f);
    if (height.value < low) height = { low, std::max(height.velocity, 0.f) };
    moves |= scale.step(leaves_ ? 0.90f : 1, leaves_ ? kLeave : kEnter, dt, 0.0004f);
    moves |= rise.step(leaves_ ? -7 : 0, leaves_ ? kLeave : kEnter, dt, 0.02f);
    moves |= round.step(leaves_, kFade, dt, 0.004f);
    if (leaves_ && hold_ > 0) return hold_ -= dt, true;
    return alpha.step(!leaves_, leaves_ ? kLeave : kFade, dt, 0.004f) || moves;
}

float IslandBody::radius() const {
    const ui::Size now   = size();
    const float    tight = std::min(now.w, now.h) / 2;
    return std::lerp(std::min(kIslandRound * scale.value, tight), std::min(kDropRound * scale.value, tight), clamp01(round.value));
}

float glide(ui::Ui & ui, float to, Swing s, float dt, ui::Here here) {
    auto & g = ui.state<std::optional<Glide>>(here);
    if (!g) g = Glide{ to };
    if (dt > 0 && g->step(to, s, dt, std::max(0.0005f * std::abs(to), 0.004f))) ui.frame_after(std::chrono::milliseconds(0));
    return g->value;
}

void dissolve(ui::Canvas & canvas, ui::Rect area, ui::Point middle, float q, const Dissolve & how, const Fn<void()> & body) {
    q = clamp01(q);
    const float k     = how.still ? 1 : std::max(std::min(std::lerp(how.small, 1.f, q), how.fit), 0.05f);
    const auto  small = canvas.transform(middle, k, k);
    canvas.soften(area, how.still ? 0 : how.blur * std::pow(1 - q, 1.35f), how.still ? q : std::pow(q, 1.2f), body);
}

void content(ui::Ui & ui, ui::Rect area, bool live, const Fn<void()> & body) { live ? ui.overlay(area, body) : (body(), ui.overlay(area, [] {})); }

}  // namespace cex::hud
