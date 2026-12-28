#include "voice_meter.hpp"

#include "glass.hpp"

#include <cmath>
#include <numbers>

namespace cex::ui {
namespace {

float part(float v) { return std::clamp(v, 0.f, 1.f); }

}  // namespace

void VoiceMeter::tick() {
    // Moves a value to a target in about `time` seconds.
    const auto  follow = [](float & v, float to, float time) { v += (to - v) * (1 - std::exp(-static_cast<float>(kTick) / time)); };
    const float db     = std::max(20 * std::log10(std::max(input_, 0.f) + 1e-6f), -120.f);
    follow(room_, db, db < room_ ? 0.3f : 6);
    const float base = std::max(room_, -60.f), least = base + 16;
    follow(peak_, db > peak_ ? db : least, db > peak_ ? 0.04f : 3);
    peak_ = std::max(peak_, least);
    // Only a voice that is really loud gets the full height.
    const float low = std::max(base + 5, peak_ - 24), to = part((db - low) / std::max(peak_ - low, 1.f)) * (0.62f + 0.38f * part((db + 58) / 40));
    follow(level_, to, to > level_ ? 0.035f : 0.13f);
    if (to == 0 && level_ < 0.002f) level_ = 0;
}

bool VoiceMeter::step(double seconds) {
    age_ += seconds;
    if (age_ > 0.15) input_ = 0;  // The readings stopped.
    for (rest_ = std::min(rest_ + seconds, 0.1); rest_ >= kTick; rest_ -= kTick) {
        tick();
        past_[head_ = (head_ + 1) % past_.size()] = level_;
        quiet_ = level_ > 0 ? 0 : std::min(quiet_ + 1, past_.size());
    }
    if (quiet_ == past_.size()) return false;
    time_ += seconds;
    return true;
}
float VoiceMeter::ago(double seconds) const {
    const double at = std::min(seconds / kTick, static_cast<double>(past_.size()) - 2);
    const auto   i  = static_cast<size_t>(at);
    const auto   v  = [&](size_t back) { return past_[(head_ + past_.size() - back) % past_.size()]; };
    return std::lerp(v(i), v(i + 1), static_cast<float>(at - static_cast<double>(i)));
}

void VoiceMeter::draw(Canvas & c, Rect r, const Look & look) const {
    constexpr float kTurn  = 2 * std::numbers::pi_v<float>;
    const float     middle = static_cast<float>(look.bars - 1) / 2, now = static_cast<float>(time_), n = static_cast<float>(look.bars);
    for (int i = 0; i < look.bars; ++i) {
        const float x = static_cast<float>(i), off = std::abs(x - middle), u = off / (middle + 1);
        const float own   = look.still ? 1 : 0.84f + 0.16f * std::sin(now * kTurn * (1.9f + 1.48f * static_cast<float>(i * 5 % look.bars) / n) + 2.4f * x);
        const float swell = look.still ? 0.04f : 0.045f + 0.04f * std::sin(now * kTurn * 0.4f - 0.7f * off);
        const float v = part(std::max(ago(off * 0.036) * (1 - 0.66f * u * u) * own, swell)), h = look.width + (r.h - look.width) * v;
        c.fill({ r.x + x * (look.width + look.gap), r.center().y - h / 2, look.width, h }, glass::ink(look.dark, 0.42f + 0.55f * part(v * 3.2f - 0.25f)), look.width / 2);
    }
}

}  // namespace cex::ui
