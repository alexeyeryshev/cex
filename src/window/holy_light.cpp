#include "holy_light.hpp"

namespace cex {
using namespace ui;

namespace {

constexpr float kHalf = 230, kAbove = 14;  // Half of the width of the light, and how far its source is above the page.

float bell(float v) { return std::exp(-v * v); }
float smooth(float from, float to, float v) { return v = std::clamp((v - from) / (to - from), 0.f, 1.f), v * v * (3 - 2 * v); }

// How much light a point of the title bar gets. `x` starts in the middle.
float light(float x, float y) {
    struct Ray {
        float angle, width, strength;
    };
    static constexpr Ray kRays[] = { { 0.00f, 0.045f, 1.0f }, { 0.27f, 0.030f, 0.7f }, { 0.50f, 0.055f, 1.0f }, { 0.74f, 0.028f, 0.6f },
                                     { 0.95f, 0.050f, 0.9f }, { 1.13f, 0.022f, 0.6f }, { 1.28f, 0.035f, 0.9f }, { 1.42f, 0.018f, 0.7f } };
    const float far = std::hypot(x, y + kAbove), angle = std::atan2(std::abs(x), y + kAbove);
    float       rays = 0;
    for (const Ray & r : kRays) rays += r.strength * bell((angle - r.angle) / r.width);
    const float glow = 0.30f * std::exp(-far / 20) + 0.10f * std::exp(-far / 70);
    return (glow + 0.26f * rays * std::exp(-far / 58)) * (1 - smooth(size::header * 0.45f, size::header, y)) * (1 - smooth(kHalf * 0.6f, kHalf, std::abs(x)));
}

Image paint(float scale, bool dark) {
    const Color           gold = rgb(dark ? 0xe7b25c : 0xe7bf6d);
    const float           most = dark ? 1 : 0.8f;
    const int             w = int(std::lround(2 * kHalf * scale)), h = int(std::lround(size::header * scale));
    std::vector<uint32_t> out;
    out.reserve(size_t(w) * size_t(h));
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const float a = most * light((float(x) + 0.5f) / scale - kHalf, (float(y) + 0.5f) / scale);
            const float noise = 52.9829189f * std::fmod(0.06711056f * float(x) + 0.00583715f * float(y), 1.f), grain = noise - std::floor(noise);  // Against stripes.
            const auto  part  = [&](float v) { return uint32_t(std::clamp(a * v * 255 + grain, 0.f, 255.f)); };
            out.push_back(part(gold.r) | part(gold.g) << 8 | part(gold.b) << 16 | part(1) << 24);
        }
    return Image::from_rgba(out, w);
}

}  // namespace

void HolyLight::draw(Ui & ui, Rect page) {
    Canvas &   c = ui.canvas();
    const Rect bar{ std::round(page.center().x) - kHalf, page.y, 2 * kHalf, size::header };
    if (!c.shows(bar)) return;
    if (const bool dark = ui.theme().dark; !picture_ || scale_ != c.scale() || dark_ != dark) picture_ = paint(scale_ = c.scale(), dark_ = dark);
    c.image(bar, picture_, 0, Fit::stretch);
}

}  // namespace cex
