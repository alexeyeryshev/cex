#include "effects.hpp"

#include "../base/cf.hpp"
#include <CoreGraphics/CoreGraphics.h>

namespace cex::guide {
namespace {

constexpr float kHandoff = 0.11f, kFrame = 1 / 60.f;  // A word needs `kHandoff` to turn from a flying word into a word of the text.

Point along(float angle, float length) { return { std::cos(angle) * length, std::sin(angle) * length }; }

Color hot_ink(const Look & c, float heat) { return c.dark ? blend(c.text, blend(c.strong, c.ember_high, .28f), heat) : blend(c.text, c.ember, .65f * heat); }

// A round soft light. The color comes from the fill of the canvas.
class SoftDot {
  public:
    SoftDot() {
        constexpr int                          kPixels = 32;  // 3 sigmas to each side.
        std::array<uint8_t, kPixels * kPixels> cover;         // 0 paints, and 255 does not.
        for (int i = 0; i < kPixels * kPixels; ++i) {
            const float x = static_cast<float>(i % kPixels) + 0.5f - kPixels / 2.f, y = static_cast<float>(i / kPixels) + 0.5f - kPixels / 2.f;
            cover[static_cast<size_t>(i)] = static_cast<uint8_t>(std::lround(255 * (1 - std::exp((x * x + y * y) / square(kPixels / 6.f) / -2))));
        }
        const Cf<CFDataRef>         data(CFDataCreate(nullptr, cover.data(), cover.size()));
        const Cf<CGDataProviderRef> provider(CGDataProviderCreateWithCFData(data.get()));
        mask_.reset(CGImageMaskCreate(kPixels, kPixels, 8, 8, kPixels, provider.get(), nullptr, false));
    }
    void draw(CGContextRef cg, Point at, float sx, float sy) const { CGContextDrawImage(cg, CGRectMake(at.x - 3 * sx, at.y - 3 * sy, 6 * sx, 6 * sy), mask_.get()); }

  private:
    Cf<CGImageRef> mask_;
};
const SoftDot & soft_dot() {
    static const SoftDot kDot;
    return kDot;
}
void set_ink(CGContextRef cg, Color c) { CGContextSetRGBFillColor(cg, c.r, c.g, c.b, c.a); }

// Draws a word around `at`, `size` points tall. The font stays the same, because a new font for each size is slow.
void draw_word(Pen & p, std::string_view word, const Type & type, Point at, float size, float tilt, Color ink) {
    const float scale = size / type.font.size, w = width(word, type) + 8;
    const auto  turn  = p.ui.canvas().transform(at, scale, scale, tilt);
    p.ui.canvas().text({ at.x - w / 2, at.y - type.line / 2, w, type.line }, word, type.font, ink, Align::center);
}
}  // namespace

// Soft dots in a row are much faster than a blur of the letters.
void draw_glow(Pen & p, std::string_view word, const Type & type, Point at, float size, float tilt, float blur, Color ink, float light, Color on) {
    const CGContextRef cg = p.ui.canvas().cg();
    if (!cg || light < 0.004f) return;
    const float w = width(word, type) * size / type.font.size, step = w / static_cast<float>(word.size()), reach = 0.45f * step + 2 * blur;
    // On the canvas, a dot has the strength of the light and is as wide as the light at half of it. The dots lie over each other, so each one gives a part.
    const float all = cover_like(on, ink, 0.5f * light * std::max(0.87f * reach / step, 1.f)), spread = 0.45f * std::sqrt(-std::log(light_like(on, ink, all / 2) / light_like(on, ink, all)));
    const float sx = spread * reach, sy = spread * (0.3f * size + 2 * blur), one = 1 - std::pow(1 - all, step / std::max(2.5f * sx, step));
    const auto  turn = p.ui.canvas().transform(at, 1, 1, tilt);
    set_ink(cg, fade(ink, one));
    for (size_t i = 0; i < word.size(); ++i) soft_dot().draw(cg, { at.x - w / 2 + (static_cast<float>(i) + 0.5f) * step, at.y }, sx, sy);
}

// --- Words in flight --------------------------------------------------------------------------------------------

Flight::Flight(Point pill, Point target, float at, float power, float land_size, size_t index) : from(pill + Point{ 0, 2 }), to(target), start(at), force(power), land(land_size) {
    const float dist = std::hypot(to.x - from.x, to.y - from.y);
    size      = std::lerp(16.f, 52.f, std::pow(force, 1.2f));
    bend      = (index % 2 ? 1.f : -1.f) * std::lerp(0.1f, 0.24f, force) * pick(static_cast<float>(index), 0.55f, 1);
    seconds   = 1.2f * std::clamp(dist / std::lerp(760.f, 2200.f, force), 0.18f, 0.85f);
    overshoot = std::cbrt(22 * std::lerp(1.6f, 3.2f, force) / (4 * std::max(dist, 60.f)));
}
Point Flight::point(float age) const {
    const float left = 1 - clamp01(age / seconds), s = 1 - (overshoot + 1) * left * left * left + overshoot * left * left;
    const Point d = to - from, middle{ from.x + d.x / 2 - d.y * bend, from.y + d.y / 2 + d.x * bend };
    const float a = square(1 - s), b = 2 * (1 - s) * s, c = s * s;
    return { a * from.x + b * middle.x + c * to.x, a * from.y + b * middle.y + c * to.y };
}
Point Flight::heading() const {
    const Point d = to - point(seconds - kFrame);
    const float n = std::max(std::hypot(d.x, d.y), 0.001f);
    return { d.x / n, d.y / n };
}
std::optional<Flight::Moment> Flight::in_air(float now) const {
    const float age = now - start, glow = std::lerp(0.08f, 0.9f, force), hot = std::max(glow, 0.75f);
    if (age < 0 || age > seconds + kHandoff) return {};
    if (age >= seconds) return Moment{ .at = to, .speed = {}, .size = land, .heat = hot, .alpha = 1 - clamp01((age - seconds) / kHandoff) };
    const Point at = point(age), before = point(age - kFrame), speed{ (at.x - before.x) / kFrame, (at.y - before.y) / kFrame };
    const float set   = smooth((age / seconds - 0.15f) / 0.7f);
    const float slope = std::abs(speed.x) > 0.001f ? std::atan(speed.y / speed.x) : 0;
    return Moment{ .at = at, .speed = speed, .size = size * std::lerp(0.3f, 1.f, std::min(10 * age, 1.f)) * std::lerp(1.f, land / size, set), .tilt = 0.22f * slope * (1 - set), .heat = std::lerp(glow, hot, set) };
}
std::optional<Flight::Rest> Flight::at_rest(float now, bool still) const {
    const float since = now - (still ? start : lands());
    if (since < 0) return {};
    if (still) return Rest{ 1, 0 };
    return Rest{ clamp01(since / kHandoff), square(clamp01(1 - std::max(since - kHandoff, 0.f) / std::lerp(0.24f, 0.42f, force))) };
}
Point Flight::kick(float t, float push, float hertz, float damping) const {
    if (t < 0 || t > 1.6f) return {};
    const float w = kTurn * hertz, swing = w * std::sqrt(1 - damping * damping), k = push * std::exp(-damping * w * t) * std::sin(swing * t) / swing;
    const Point u = heading();
    return { u.x * k, u.y * k };
}

void draw_flying(Pen & p, std::string_view word, const Type & type, const Flight::Moment & m) {
    if (!p.ui.drawing()) return;
    const Color ink   = hot_ink(p.c, m.heat);
    const auto  seen  = [&](float light) { return cover_like(p.c.page, ink, light); };
    const float speed = std::hypot(m.speed.x, m.speed.y), alpha = seen(m.alpha);
    if (m.heat > 0.08f) draw_glow(p, word, type, m.at, m.size, m.tilt, 0.14f * m.size, p.c.glow(0.35f + 0.4f * m.heat), std::min(0.42f * (0.22f + 0.7f * m.heat), 0.65f) * m.alpha, p.c.page);
    if (speed <= 60) return draw_word(p, word, type, m.at, m.size, m.tilt, fade(ink, alpha));
    // Copies along the last 7.5 ms of the way blur into one.
    const float copies = std::clamp(std::ceil(speed * 0.0075f / 0.8f), 4.f, 10.f), smear = -std::log(1 - seen(0.69f));
    for (float i = 0.5f; i < copies; ++i) {
        const float back = i / copies - 0.5f, a = 1 - std::exp(-smear * (1 - 1.7f * back * back) / copies);
        draw_word(p, word, type, { m.at.x - m.speed.x * back * 0.0075f, m.at.y - m.speed.y * back * 0.0075f }, m.size, m.tilt, fade(ink, a * alpha));
    }
    draw_word(p, word, type, m.at, m.size, m.tilt, fade(ink, seen(0.55f) * alpha));
}
void draw_landed(Pen & p, std::string_view word, const Type & type, Point middle, const Flight::Rest & rest, float now, size_t index) {
    const float flicker = 0.88f + 0.12f * std::sin(32 * now + 1.7f * static_cast<float>(index));
    const Color ink     = hot_ink(p.c, rest.heat);
    if (rest.heat > 0.05f) draw_glow(p, word, type, middle, type.font.size, 0, 1 + 2.6f * rest.heat, p.c.ember, (p.c.dark ? 0.34f : 0.2f) * rest.heat * rest.alpha * flicker, p.c.page);
    p.text({ middle.x - width(word, type) / 2, middle.y - type.line / 2 }, word, type, fade(ink, cover_like(p.c.page, ink, rest.alpha)));
}
void draw_impact(Pen & p, const Flight & f, size_t index, float now) {
    const float t = now - f.lands();
    if (t < 0 || t > 0.35f || f.force <= 0.4f || !p.ui.drawing()) return;
    if (const float u = t / 0.2f, a = std::lerp(0.25f, 0.55f, f.force) * square(1 - u); u < 1 && a > 0.02f && f.force > 0.42f) {
        const float r = std::lerp(18.f, 44.f, f.force) * ease_out(u);
        p.ui.canvas().stroke(ui::Path().ellipse({ f.to.x - r, f.to.y - r, 2 * r, 2 * r }), fade(p.c.glow(0.85f - 0.5f * u), a), { .width = std::lerp(1.f, 1.6f, f.force) * (1 - 0.65f * u) });
    }
    const Point u    = f.heading();
    const float back = std::atan2(-u.y, -u.x);
    for (int n = 0; n < static_cast<int>(std::lerp(3.f, 10.f, f.force) + 0.5f); ++n) {
        const float seed = static_cast<float>(index) * 97 + static_cast<float>(n) * 7, life = pick(seed + 5, 0.12f, 0.28f);
        if (t >= life) continue;
        const float graze = n % 3 ? pick(seed, -0.7f, 0.7f) : n % 2 ? -1.15f : 1.15f;
        const Point v     = along(back + graze, pick(seed + 1, 160, 560) * std::lerp(0.5f, 1.f, f.force)) + Point{ 45 * u.x, -pick(seed + 4, 20, 85) };
        const Point at    = f.to + Point{ pick(seed + 2, -2.5f, 2.5f), pick(seed + 3, -2.5f, 2.5f) };
        const float left  = 1 - t / life;
        p.ui.canvas().line(thrown(at, v, std::max(t - 0.0076f, 0.f), 4.6f, 360), thrown(at, v, t + 0.0076f, 4.6f, 360), fade(p.c.glow(pick(seed + 6, 0.45f, 0.92f) * left), 0.85f * left), { .width = pick(seed + 7, 1.1f, 1.8f) });
    }
}
void draw_caret(Pen & p, Point at, float line) {
    const float inset = std::round(0.11f * line);
    p.fill({ at.x, at.y + inset, std::max(line / 12, 1.5f), line - 2 * inset }, p.c.dark ? p.c.focus : p.c.accent, 0.75f);
}

// --- Confetti ---------------------------------------------------------------------------------------------------

void draw_confetti(Pen & p, Rect stage, float t) {
    if (t < 0 || t >= kConfettiSeconds || !p.ui.drawing()) return;
    static constexpr Tint kColors[]{ Tint::cobalt, Tint::amber, Tint::mint, Tint::coral, Tint::lilac, Tint::yuzu, Tint::blue };
    const float a  = p.still ? clamp01(t / 0.25f) * (1 - clamp01((t - 1.4f) / 0.6f)) : 1 - clamp01((t - 1.8f) / 0.6f);
    const float at = p.still ? 0.9f : t;
    for (size_t i = 0; i < 110; ++i) {
        const float seed = static_cast<float>(i * 11 + 3), side = i % 2 ? -1 : 1, angle = pick(seed, 0.95f, 1.45f), speed = pick(seed + 1, 420, 820), flutter = pick(seed + 2, 0, kTurn);
        Point       c = thrown({ i % 2 ? stage.right() - 24 : stage.x + 24, stage.y + 0.62f * stage.h }, { std::cos(angle) * speed * side, -std::sin(angle) * speed }, at, 2.4f, 560);
        c.x += 9 * std::sin(at * pick(seed + 3, 4, 7) + flutter) * std::min(at, 1.f);
        // The paper turns in the picture and around its long axis.
        const Point w = along(pick(seed + 4, -9, 9) * at + flutter, pick(seed + 6, 1.5f, 2.5f) * std::cos(at * pick(seed + 5, 6, 12) + flutter)), h = along(pick(seed + 4, -9, 9) * at + flutter + kPi / 2, pick(seed + 7, 3, 4.5f));
        p.ui.canvas().fill(ui::Path().move(c - w - h).line(c + w - h).line(c + w + h).line(c - w + h).close(), fade(p.c.hue(kColors[i % 7]).pure, a));
    }
}

// --- Fireworks --------------------------------------------------------------------------------------------------

namespace {

// One rocket: when it starts, where it bursts on the stage, and its sparks. The sparks of a willow are long and crackle.
struct Shell {
    float delay;
    Point at;
    float drift;
    Tint  hue, second;
    int   sparks;
    float speed;
    bool  willow, near;

    [[nodiscard]] Point climb(float t, float phase) const {
        const float u = clamp01(t / kRise), left = 1 - u;
        return { at.x + drift * left + 2 * std::sin(31 * t + phase) * left, 600 + (at.y - 600) * (1 - left * left) };
    }
    static constexpr float kRise = 0.38f;
};
constexpr Shell kShells[]{
    { 0, { -111, 76.12f }, 40, Tint::amber, Tint::yuzu, 170, 250, false, false },
    { 0.3f, { 534, 34.6f }, -30, Tint::cobalt, Tint::blue, 260, 420, true, true },
    { 0.62f, { 621, 276.8f }, -40, Tint::coral, Tint::lilac, 140, 230, false, false },
    { 0.95f, { -38, 190.3f }, 35, Tint::yuzu, Tint::amber, 240, 400, false, true },
};

constexpr Ink kWhiteHot{ 1, .97f, .92f, 1 }, kEmberLight{ 1, .36f, .08f, 1 };
Ink pure(Tint t) { return hud::ink(look(true).hue(t).pure); }

// A spark that flies from `tail` to `head`: a hot core in a soft halo. `rest` is the light at the tail.
void add_spark(Lights & lights, Point tail, Point head, const Ink & light, float k, float half, float halo, float rest) {
    const float w = std::max(half, .4f), core = k * std::min(2.4f * half, 1.f), length = std::hypot(head.x - tail.x, head.y - tail.y);
    lights.dot(head, halo, light, .32f * k);
    if (length < 1) return lights.disc(head, w, light, core);
    lights.line(tail, head, w, light, core, rest);
    if (length > 2 * halo) lights.line(tail, head, 1.5f * halo, light, .13f * k, rest);
}

}  // namespace

Fireworks::Fireworks(Rect card, float t, bool still) : t_(t), sparks_(!still) {
    if (t < 0 || t >= kFireworksSeconds) return;
    if (still) flashes_ = { { { card.center().x, card.y + .4f * card.h }, mix(pure(Tint::amber), kWhiteHot, .4f), .55f * smooth(t / .25f) * (1 - smooth((t - .35f) / .55f)), 420 } };
    for (const Shell & s : kShells) {
        const float age = t - s.delay - Shell::kRise;
        if (!still && age > 0 && age < 1.5f) flashes_.push_back({ s.at, mix(pure(s.hue), kWhiteHot, .35f), (s.near ? 3.2f : 1.2f) * smooth(age / .025f) * std::exp(-age / .26f), s.near ? 400.f : 290.f });
    }
}

std::vector<Glow> Fireworks::on(const Look & look, Color surface) const {
    std::vector<Glow> glows;
    for (const Flash & f : flashes_) glows.append_range(burst(look, surface, f.at, f.light, f.strength, f.reach));
    return glows;
}
Layer Fireworks::start(const Pen & p, Painter & painter) const {
    if (t_ < 0 || t_ >= kFireworksSeconds || !p.ui.drawing()) return {};
    Lights lights(p.c, { .gain = 1.4f, .depth = 1.6f });
    for (const Glow & g : on(p.c, p.c.page)) lights.add(g);
    const Ink gold = mix(pure(Tint::amber), kWhiteHot, .5f);
    for (size_t n = 0; sparks_ && n < std::size(kShells); ++n) {
        const Shell & shell = kShells[n];
        const float   st = t_ - shell.delay, phase = static_cast<float>(n), salt = 16 * phase, bright = shell.near ? 1.3f : .6f, half = shell.near ? 1.25f : .75f, halo = shell.near ? 1.7f : 2.3f;
        if (st < 0) continue;
        if (st < Shell::kRise) {
            const Point head = shell.climb(st, phase);
            add_spark(lights, shell.climb(std::max(st - .14f, 0.f), phase), head, gold, 1.1f * std::min(bright, 1.f), .75f * half, 2.2f, 0);
            add_spark(lights, head, head, kWhiteHot, 1.4f * std::min(bright, 1.f), 1.1f * half, 3.5f, 1);
            for (float k = 0; k < 14; ++k) {
                const float shed = noise(k, salt + 3) * st, age = st - shed;
                if (age > .45f) continue;
                const Point at = thrown(shell.climb(shed, phase), { 30 * (noise(k, salt + 4) - .5f), 20 + 30 * noise(k, salt + 5) }, age, 2.3f, 90);
                add_spark(lights, at, at, gold, .55f * square(1 - age / .45f), .4f, 1.4f, 1);
            }
            continue;
        }
        const float age = st - Shell::kRise, bang = std::exp(-age / .06f);
        const Ink   hue = pure(shell.hue), second = pure(shell.second);
        if (bang > .02f) add_spark(lights, shell.at, shell.at, mix(hue, kWhiteHot, bang), 4 * std::min(bright, 1.1f) * bang, 1.6f * half * bang, 2.4f + 1.2f * (1 - bang), 1);
        // In the first moments all sparks are in one point. Their light comes when they part.
        const float parted = std::clamp(std::pow((1 - std::exp(-2.3f * age)) / .45f, 6.f), .002f, 1.f);
        for (int i = 0; i < shell.sparks; ++i) {
            const float s = static_cast<float>(i), life = (shell.willow ? 1.85f : 1.55f) * (.75f + .45f * noise(s, salt + 1)), u = age / life;
            if (u >= 1) continue;
            const float heat = std::exp(-age / .07f), z = 2 * noise(s, salt + 2) - 1;
            float       k    = std::pow(1 - u, 1.3f) * (1 + .5f * heat) * parted * bright;
            if (u > .62f && (shell.willow || noise(s, salt + 8) < .35f)) k *= noise(std::floor(24 * age) + 13 * s, salt + 9) > .55f ? 1.9f : .12f;
            if (k < .01f) continue;
            const Point v = along(kTurn * noise(s, salt + 6), shell.speed * (.92f + .16f * noise(s, salt + 7)) * std::sqrt(1 - z * z));
            const Ink   tone = mix(mix(mix(hue, second, .35f * noise(s, salt + 10)), kWhiteHot, heat), kEmberLight, smooth((u - .55f) / .45f));
            add_spark(lights, thrown(shell.at, v, std::max(age - (shell.willow ? .24f : .045f), 0.f), 2.3f, 90), thrown(shell.at, v, age, 2.3f, 90), tone, 1.1f * k, half * (.35f + .5f * std::sqrt(1 - u)), halo + .5f * heat, shell.willow ? 0 : .5f);
        }
    }
    return lights.start(p, painter);
}

}  // namespace cex::guide
