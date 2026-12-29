// The key of a keyboard in the shortcut settings: a cap with a rolled edge and a shallow dish, seen from 22 degrees in
// front of the keyboard. For each pixel, a ray walks to the surface of the cap. A key has about 9000 pixels and changes
// only while it moves, so the processor draws it in 2 ms and no window needs a Metal device for it.
#include "ui.hpp"

#include <bit>
#include <simd/simd.h>

namespace cex::ui {
namespace {

using Lanes = simd_float4;  // The four samples of a pixel.
constexpr float kSin = 0.375f, kCos = 0.927025f;

// Everything that changes the picture of a key. Lengths are in points of a key with a height of 50.
struct KeyLook {
    Size  size;    // Of the key.
    float pixels;  // For each point.
    float travel;  // How far the key is down.
    Color resin, glow, floor;  // The floor is what the shadow falls on.
    Point lamp;    // The light follows the pointer.
    bool  operator==(const KeyLook &) const = default;
};
constexpr float kMargin = 14;  // For the shadow.

Lanes square(Lanes v) { return v * v; }
Lanes above(Lanes v, float low = 0) { return simd::max(v, Lanes(low)); }
Lanes unit(Lanes v) { return simd::clamp(v, Lanes(0.f), Lanes(1.f)); }

Color linear(Color c) { return { to_light(c.r), to_light(c.g), to_light(c.b), c.a }; }
Lanes encode(Lanes v) {
    const Lanes a = simd::sqrt(above(v)), b = simd::sqrt(a);
    return above(0.585122f * a + 0.783140f * b - 0.368263f * simd::sqrt(b));  // Close to `from_light`, but fast.
}

struct Cap {
    Lanes hx, hy, top;  // Half of the size on the keyboard, and the height above it.

    // The distances to the outline and to the surface. They are negative inside.
    static Lanes outline(Lanes x, Lanes y, Lanes hx, Lanes hy) {
        const Lanes dx = simd::abs(x) - hx + 10.f, dy = simd::abs(y) - hy + 10.f;
        return simd::sqrt(square(above(dx)) + square(above(dy))) + simd::min(simd::max(dx, dy), Lanes(0.f)) - 10.f;
    }
    [[nodiscard]] Lanes surface(Lanes x, Lanes y, Lanes z) const {
        const Lanes dish  = 0.86f * above(1.f - 0.77f * square(x / hx) - 0.23f * square(y / hy));
        const Lanes taper = 1.1f + 0.125f * (z - top), bevel = simd::min(Lanes(2.35f), 0.48f * top);
        const Lanes a = outline(x, y, hx - taper, hy - taper) + bevel, b = simd::max(z - top + dish, -z - 1.15f) + bevel;
        return simd::min(simd::max(a, b), Lanes(0.f)) + simd::sqrt(square(above(a)) + square(above(b))) - bevel;
    }
};

// The light of a lamp in a mirror direction. A higher `sharp` makes a smaller spot.
Lanes spot(const Lanes (&mirror)[3], float x, float y, float z, float sharp) {
    const simd_float3 lamp = simd::normalize(simd_float3{ x, y, z });
    return simd::exp2(sharp * (mirror[0] * lamp.x + mirror[1] * lamp.y + mirror[2] * lamp.z - 1.f));
}

// The color and the coverage of one pixel. The color includes the coverage. The colors of `k` are linear.
simd_float4 key_pixel(const KeyLook & k, const Cap & cap, Lanes px, Lanes py) {
    const Lanes x = px, floor_y = (py - 2.f) / kCos;
    const Lanes around = Cap::outline(x, floor_y, cap.hx, cap.hy), cast = Cap::outline(x - 0.07f * cap.top, floor_y - 0.15f * cap.top, cap.hx, cap.hy);
    const Lanes shade = 0.38f * simd::exp2(-1.48f * above(around)) + 0.36f * simd::exp2(-above(cast) / (0.42f + 0.16f * cap.top));
    const auto  average = [](Lanes v) { return simd::reduce_add(v) / 4; };
    const Lanes dark = encode(k.floor.g * (1.f - shade)), alpha = 1.f - dark / encode(k.floor.g);
    const auto  bounce = [&](float glow) { return k.glow.a > 0 ? encode(k.floor.g * (1.f - shade) + glow * k.glow.a * 0.14f * shade) - dark : Lanes(0.f); };
    const simd_float4 floor{ average(bounce(k.glow.r)), average(bounce(k.glow.g)), average(bounce(k.glow.b)), average(alpha) };
    if (simd::all(around > 4.6f)) return floor;

    const Lanes far = (cap.top + 0.1f) / kCos;
    Lanes       y = floor_y + far * kSin, z = far * kCos;
    for (int i = 0; i < 22; ++i) {
        const Lanes step = cap.surface(x, y, z);
        if (simd::all(step < 0.014f | z < 0.f)) break;
        const Lanes walk = simd::select(0.93f * step, Lanes(0.f), step < 0.014f);
        y -= walk * kSin, z -= walk * kCos;
    }
    const auto hit = z >= 0.f & cap.surface(x, y, z) <= 0.025f & around <= 4.6f;
    if (!simd::any(hit)) return floor;

    constexpr float e = 0.035f;
    Lanes nx = cap.surface(x + e, y, z) - cap.surface(x - e, y, z), ny = cap.surface(x, y + e, z) - cap.surface(x, y - e, z), nz = cap.surface(x, y, z + e) - cap.surface(x, y, z - e);
    const Lanes length = simd::rsqrt(square(nx) + square(ny) + square(nz));
    nx *= length, ny *= length, nz *= length;
    const Lanes facing = ny * kSin + nz * kCos;
    const Lanes mirror[3] = { 2.f * facing * nx, 2.f * facing * ny - kSin, 2.f * facing * nz - kCos };

    const simd_float3 sun = simd::normalize(simd_float3{ -0.42f, -0.77f, 0.82f });
    const Lanes diffuse = 0.30f + 0.66f * unit(nx * sun.x + ny * sun.y + nz * sun.z) + 0.12f * unit(nz);
    const Lanes low = unit((z + 1.2f) / 4.9f), open = low * low * (3.f - 2.f * low);  // Less light reaches the lower part of the wall.
    const Lanes graze = square(1.f - unit(facing)), under = unit((ny - 0.12f) / 0.83f);
    const Lanes satin = spot(mirror, -0.38f + k.lamp.x, -0.85f + k.lamp.y, 0.68f, 5), strip = spot(mirror, -0.33f + k.lamp.x, -0.94f, 0.12f + k.lamp.y, 23), rim = spot(mirror, 0.92f, -0.60f, 0.10f, 18);
    const Lanes base  = diffuse * (0.42f + 0.58f * open) * (1.f - 0.088f * (y / cap.hy) - 0.085f * k.travel);
    const Lanes light = (0.010f + 0.018f * satin) * unit(nz) + 0.164f * strip + 0.053f * rim + 0.075f * graze * open + 0.006f * under * under * (3.f - 2.f * under) * open;
    const Lanes warm  = k.glow.a * (0.08f + 0.39f * unit(ny) * open);

    const auto  channel = [&](float resin, float glow) { return average(simd::select(bounce(glow), encode(base * resin + light + warm * glow), hit)); };
    return { channel(k.resin.r, k.glow.r), channel(k.resin.g, k.glow.g), channel(k.resin.b, k.glow.b), average(simd::select(alpha, Lanes(1.f), hit)) };
}

Image draw_key(KeyLook k) {
    k.resin = linear(k.resin), k.glow = linear(k.glow), k.floor = linear(k.floor);
    const Cap   cap{ Lanes(k.size.w / 2), Lanes((k.size.h / 2 - 2) / kCos), Lanes(10.5f - k.travel / kSin) };
    const float zoom = k.pixels;
    const int   w = static_cast<int>(std::lround((k.size.w + 2 * kMargin) * zoom)), h = static_cast<int>(std::lround((k.size.h + 2 * kMargin) * zoom));
    std::vector<uint32_t> out;
    out.reserve(static_cast<size_t>(w) * static_cast<size_t>(h));
    // A turned grid of samples keeps the edge stable while the key moves by less than a pixel.
    const Lanes gx = { 0.125f, -0.375f, -0.125f, 0.375f }, gy = { 0.375f, 0.125f, -0.375f, -0.125f };
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const simd_float4 c = key_pixel(k, cap, (static_cast<float>(x) + 0.5f - static_cast<float>(w) / 2 + gx) / zoom, (static_cast<float>(y) + 0.5f - static_cast<float>(h) / 2 + gy) / zoom);
            out.push_back(std::bit_cast<uint32_t>(simd_uchar(simd::clamp(c, simd_float4(0.f), simd_float4(1.f)) * 255.f + 0.5f)));
        }
    return Image::from_rgba(out, w);
}

float snap(float v) { return std::floor(v * 2 + 0.5f) / 2; }

// Of the legend on a key with a height of 50.
float legend_size(std::string_view label, std::string_view side, std::string_view symbol) {
    const size_t chars = count_chars(label);
    if (!symbol.empty()) return 13;
    return chars > 5 || (chars > 1 && !side.empty()) ? 16 : chars > 1 || !side.empty() ? 19 : 22;
}

}  // namespace

float Ui::keycap_width(std::string_view label, std::string_view side, std::string_view symbol) {
    const float least = side.empty() && symbol.empty() ? 54 : 60;
    return symbol.empty() && count_chars(label) > 1 ? std::max(least, text_width(label, { .size = legend_size(label, side, symbol) }) + 32) : least;
}

void Ui::keycap(Rect r, std::string_view label, float press, std::string_view side, std::string_view symbol, Here here) {
    struct State {
        KeyLook look;
        Image   picture;
    };
    State &     k     = state_for<State>(id(here));
    const float scale = r.h / 50, travel = 2.75f * press;
    const Point middle = r.center(), d{ (pointer_.x - middle.x) / r.w, (pointer_.y - middle.y) / r.h };
    const float near  = std::max(1 - d.x * d.x - d.y * d.y, 0.f);
    const auto  round = [](float v) { return std::round(v * 100) / 100; };  // Fewer new pictures while the pointer moves.
    const KeyLook now{ { r.w / scale, r.h / scale }, scale * canvas_->scale(), travel, mix(theme_.thumb, theme_.knob, near * 0.012f), fade(theme_.accent, theme_.skin == Skin::standard ? 0 : press), theme_.card, { round(near * d.x * 0.55f), round(near * d.y * 0.4f) } };
    const Rect around = r.inset(-kMargin * scale);
    if (pass_ == Pass::event && now.lamp != k.look.lamp) redraw(around);
    if (!canvas_->shows(around)) return;
    if (!k.picture || k.look != now) k = { now, draw_key(now) };
    canvas_->image(around, k.picture, 0, Fit::stretch);

    // The legend moves with the top of the cap.
    const float legend = snap(middle.y + (travel - 1.6f) * scale) + 0.5f;
    const Font  font{ .size = legend_size(label, side, symbol) * scale };
    const Color ink = mix(theme_.text, theme_.accent_ink, now.glow.a * 0.55f);
    const float y   = legend - (side.empty() ? 0 : 6 * scale) + font.size * (label == "⌃" ? 0.09f : -0.065f);
    Rect        box{ r.x, y - 12, r.w, 24 };
    if (!symbol.empty()) {
        const float g = 20 * scale, w = g + 4 * scale + text_width(label, font);
        box.cut_left((r.w - w) / 2);
        canvas_->symbol(box.cut_left(g).centered({ g, g }), symbol, g - 2, ink);
        box.cut_left(4 * scale);
    }
    canvas_->text(box, label, font, ink, symbol.empty() ? Align::center : Align::left);
    if (!side.empty()) canvas_->text({ r.x, legend + 10 * scale - 8, r.w, 16 }, side, { .size = size::micro * scale, .weight = Weight::medium }, theme_.text2, Align::center);
}

}  // namespace cex::ui
