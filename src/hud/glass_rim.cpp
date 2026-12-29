#include "glass_rim.hpp"

#include "../base/log.hpp"
#include "../ui/glass.hpp"

namespace cex::hud {
namespace {

using namespace std::chrono_literals;

constexpr float kBreath = 1.9f, kFlash = 0.275f;  // Seconds.
constexpr Swing kPause  = swing(0.42f);

}  // namespace

// --- The motion --------------------------------------------------------------------------------------------------

void IslandLight::launch() {
    *this = {};
    red_  = { .strength = { 1 }, .age = 0, .angle = { 0, 41 }, .home = 2 * kTurn, .omega = 9.6f, .dock = 0 };
}

float IslandLight::green() const {
    const float t = sent_ - 0.06f;
    return smooth(0, 0.16f, t) * std::exp(-std::max(t - 0.26f, 0.f) / 0.34f);
}

std::optional<std::chrono::milliseconds> IslandLight::step(const Aim & aim, float dt) {
    dt = std::clamp(dt, 0.f, 0.05f);
    const bool red = aim.color == Color::red, amber = aim.color == Color::amber;
    Red &      r   = red_;
    bool       moves = r.strength.step(red, red ? swing(0.18f) : amber ? kPause : swing(0.80f), dt);
    moves |= amber_.step(amber, kPause, dt);
    moves |= sent_ >= 0;
    if (sent_ >= 0) sent_ += dt;
    if (sent_ > 0.32f && green() < 0.004f) sent_ = -1;
    if (!red && r.strength.value <= 0) return r = {}, moves ? std::optional(0ms) : std::nullopt;

    // A light that follows a value stops there, because a light at rest needs no frames.
    const auto follow = [dt](float & v, float to, float up, float down) {
        const float before = std::exchange(v, chase(v, to, up, down, dt));
        if (std::abs(v - to) < 0.001f) v = to;
        return v != before;
    };
    const float voice = aim.still ? 0 : clamp01(aim.level), breath = aim.still ? 0 : clamp01(aim.breath);
    if (breath > 0) r.breath = wrap(r.breath + dt, kBreath);
    bool speaks = follow(r.voice, voice, 0.075f, 0.260f);
    speaks |= follow(r.fast, voice, 0.022f, 0.105f);
    speaks |= follow(r.slow, voice, 0.220f, 0.460f);
    const float floor    = aim.still ? 0.22f : aim.runs ? 0.80f : red ? 0.15f + 0.07f * breath * std::sin(r.breath / kBreath * kTurn) : 0;
    const bool  breathes = follow(r.floor, floor, 0.12f, 0.20f) || breath > 0;
    r.age                = std::min(r.age + dt, 1.f);
    if (aim.still) {
        r.age = r.dock = 1, r.angle = {}, r.home = 0, r.docks = true;
    } else if (aim.runs) {
        if (std::exchange(r.docks, false)) r.angle.velocity = 3.2f;
        const float speed = 1.25f * (1.35f + 4.4f * std::max(r.voice, r.floor) + 4.8f * r.onset());
        r.angle.velocity  = chase(r.angle.velocity, speed, 0.10f, 0.24f, dt);
        r.angle.value     = wrap(r.angle.value + r.angle.velocity * dt, kTurn);
        r.dock            = chase(r.dock, 0, 0.16f, dt);
        moves             = true;
    } else {
        // If its home is too near to stop there, the light makes one more turn.
        if (!std::exchange(r.docks, true)) r.omega = 7.6f, r.home = kTurn - r.angle.value < 2.2f ? 2 * kTurn : kTurn;
        moves |= r.angle.step(r.home, r.omega, dt);
        moves |= follow(r.dock, smooth(1.85f, 0, std::abs(r.home - r.angle.value)), 0.055f, 0.12f);
        if (r.angle.value == r.home) r.angle = {}, r.home = 0;
    }
    if (moves || r.age < kFlash || (speaks && !aim.calm)) return 0ms;
    return speaks || breathes ? std::optional(33ms) : std::nullopt;
}

IslandGlow IslandLight::glow() const {
    const Red & r     = red_;
    const float flash = smooth(0, 0.048f, r.age) * (1 - smooth(0.048f, kFlash, r.age));
    return { .light = { wrap(r.angle.value, kTurn), r.dock, clamp01(std::max(r.voice, r.floor) + 0.68f * flash), clamp01(r.onset() + flash) },
             .red = clamp01(r.strength.value), .amber = clamp01(amber_.value), .green = green() };
}

// --- The picture -------------------------------------------------------------------------------------------------

void GlassRim::prepare(Fn<void()> ready) {
    if (alive_) return;
    alive_ = std::make_unique<Alive>();
    in_background([this, ready = std::move(ready), alive = alive_->weak()]() mutable {
        on_main([this, ready = std::move(ready), alive, made = Renderer::make()]() mutable {
            if (!made) return log("{}", made.error().message);
            if (alive.expired()) return;
            renderer_ = std::move(*made);
            ready();
        });
    }, Qos::interactive);
}
void GlassRim::free() { alive_.reset(), renderer_.reset(), picture_ = {}, shown_ = {}; }

ui::Glass island_glass(float radius) {
    return { .radius = radius, .tint = ui::fade(ui::glass::kSmoke, 0.5f), .clear = true, .edge = false, .flat = ui::fade(ui::glass::kSmoke, 0.8f) };
}

void GlassRim::draw(ui::Canvas & canvas, Rect island, float radius, const IslandGlow & glow) {
    if (!canvas.cg()) return;
    canvas.fill(island, ui::fade(ui::glass::kSmoke, 0.22f * smooth(0, 160, island.h - 44)), radius);  // The small text of a tall island needs a darker background.
    if (!renderer_) return canvas.border(island, { ui::gray(255, 0.18f), 0.5f }, radius);
    const float scale = canvas.scale();
    const Size  size{ std::ceil(island.w * scale) / scale, std::ceil(island.h * scale) / scale };  // The picture has whole pixels.
    if (const Shown now{ island.size(), radius, scale, glow }; now != shown_) {
        shown_ = now;
        sketch_.clear();
        sketch_.island({ 0, 0, island.w, island.h }, radius, glow);
        picture_ = renderer_->picture(sketch_, size, scale);
    }
    canvas.image({ island.x, island.y, size.w, size.h }, picture_, 0, ui::Fit::stretch);
}

}  // namespace cex::hud
