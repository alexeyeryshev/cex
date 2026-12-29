#include "voice_meter.hpp"

#include "glass.hpp"

#include <cmath>
#include <numbers>

namespace cex::ui {
namespace {

float part(float v) { return std::clamp(v, 0.f, 1.f); }
float decibels(float rms) { return std::max(20 * std::log10(std::max(rms, 0.f) + 1e-6f), -120.f); }

}  // namespace

// Only a voice that is really loud gets the full height.
float VoiceMeter::target() const {
    const float db = decibels(input_), low = std::max(std::max(room_, -60.f) + 5, peak_ - 24);
    return part((db - low) / std::max(peak_ - low, 1.f)) * (0.62f + 0.38f * part((db + 58) / 40));
}
void VoiceMeter::tick() {
    // Moves a value to a target in about `time` seconds.
    const auto  follow = [](float & v, float to, float time) { v += (to - v) * (1 - std::exp(-static_cast<float>(kTick) / time)); };
    const float db     = decibels(input_);
    follow(room_, db, db < room_ ? 0.3f : 6);
    const float least = std::max(room_, -60.f) + 16;
    follow(peak_, db > peak_ ? db : least, db > peak_ ? 0.04f : 3);
    peak_          = std::max(peak_, least);
    const float to = target();
    follow(level_, to, to > level_ ? 0.035f : 0.13f);
    if (to == 0 && level_ < 0.002f) level_ = 0;
}

bool VoiceMeter::step(double seconds) {
    age_ += seconds, time_ += std::min(seconds, 0.1);
    if (age_ > 0.15) input_ = 0;  // The readings stopped.
    for (rest_ = std::min(rest_ + seconds, 0.1); rest_ >= kTick; rest_ -= kTick) {
        tick();
        past_[head_ = (head_ + 1) % past_.size()] = level_;
        quiet_ = level_ > 0 ? 0 : std::min(quiet_ + 1, past_.size());
    }
    return quiet_ < past_.size();
}
float VoiceMeter::ago(double seconds) const {
    const double at = std::min(seconds / kTick, static_cast<double>(past_.size()) - 2);
    const auto   i  = static_cast<size_t>(at);
    const auto   v  = [&](size_t back) { return past_[(head_ + past_.size() - back) % past_.size()]; };
    return std::lerp(v(i), v(i + 1), static_cast<float>(at - static_cast<double>(i)));
}

float VoiceMeter::bar(int i, int n, bool still, float later) const {
    constexpr float kTurn  = 2 * std::numbers::pi_v<float>;
    const float     middle = static_cast<float>(n - 1) / 2, x = static_cast<float>(i), off = std::abs(x - middle), u = off / (middle + 1), now = static_cast<float>(time_) + later;
    const float     own    = still ? 1 : 0.84f + 0.16f * std::sin(now * kTurn * (1.9f + 1.48f * static_cast<float>(i * 5 % n) / static_cast<float>(n)) + 2.4f * x);
    const float     swell  = still ? 0.04f : 0.045f + 0.04f * std::sin(now * kTurn * 0.4f - 0.7f * off);
    return part(std::max(ago(off * 0.036) * (1 - 0.66f * u * u) * own, swell));
}
void VoiceMeter::draw(Canvas & c, Rect r, const Look & look) const {
    for (int i = 0; i < look.bars; ++i) {
        const float x = static_cast<float>(i), v = bar(i, look.bars, look.still), h = look.width + (r.h - look.width) * v;
        const float ink = look.quiet ? 0.30f + 0.38f * part(v * 2.4f - 0.2f) : 0.42f + 0.55f * part(v * 3.2f - 0.25f);
        c.fill({ r.x + x * (look.width + look.gap), r.center().y - h / 2, look.width, h }, glass::ink(look.dark, ink), look.width / 2);
    }
}

}  // namespace cex::ui
