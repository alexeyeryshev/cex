#include "strike.hpp"

namespace cex::guide {
namespace {

constexpr Point kFrom{ kPracticePill.x, kPracticePill.y - 15 };

// --- Chance -----------------------------------------------------------------------------------------------------

constexpr uint32_t scramble(uint32_t seed, uint32_t salt) {
    uint32_t h = seed * 0x9E3779B1u ^ salt * 0x85EBCA77u;
    h = (h ^ h >> 15) * 0x2C1B3C6Du;
    h = (h ^ h >> 12) * 0x297A2D39u;
    return h ^ h >> 15;
}
constexpr float chance(uint32_t seed, uint32_t salt) { return static_cast<float>(scramble(seed, salt) >> 8) / 16777216.f; }
constexpr float chance(uint32_t seed, uint32_t salt, float a, float b) { return std::lerp(a, b, chance(seed, salt)); }

// Adds a row of smooth noise, which has one random value for each unit of the plane. `step` is the distance between two places of the row.
void add_noise(std::span<float> row, Point from, float step, uint32_t salt, float strength) {
    const auto     column = [&](size_t i) { return from.x + step * static_cast<float>(i); };
    const float    y = std::floor(from.y), down = smooth(from.y - y);
    const uint32_t line = static_cast<uint32_t>(static_cast<int>(y)) * 0x27D4EB2Fu;
    for (size_t i = 0; i < row.size();) {
        const float    cell = std::floor(column(i));
        const uint32_t at   = static_cast<uint32_t>(static_cast<int>(cell)) + line, below = at + 0x27D4EB2Fu;
        const float    left = std::lerp(chance(at, salt), chance(below, salt), down), right = std::lerp(chance(at + 1, salt), chance(below + 1, salt), down);
        const size_t   end  = std::clamp(static_cast<size_t>((cell + 1 - from.x) / step), i + 1, row.size());
        for (; i < end; ++i) {
            const float u = column(i) - cell;
            row[i] += strength * (left + (right - left) * u * u * (3 - 2 * u));
        }
    }
}

// --- Lightning --------------------------------------------------------------------------------------------------

struct Tones {
    Ink core, corona;
    explicit Tones(const Look & c) : core(hud::ink(c.dark ? c.strong : c.glow(1))), corona(hud::ink(c.glow(c.dark ? .55f : .6f))) {}
};

// A bolt has three strokes that follow the same way. Each one is bright for a moment, and then it glows for a while.
constexpr uint32_t kStrokes = 3;
struct Stroke {
    float core = 0, glow = 0;
};
Stroke stroke_at(uint32_t seed, uint32_t k, float since) {
    constexpr float kGlows = .6f, kHolds = .014f;
    for (uint32_t i = 0; i < k; ++i) since -= chance(seed, 101 + i, .045f, .11f);
    if (since < 0 || since >= kGlows) return {};
    const float power = (k ? chance(seed, 211 + k, .55f, .95f) : 1) * (1 - smooth(2 * since / kGlows - 1));
    return { power * std::exp(-std::max(since - kHolds, 0.f) / .03f), .45f * power * std::exp(-since / .065f) };
}
// Before the first stroke, a weak light feels its way to the card in steps. Returns how far it is, or 0.
float leader(float since) { return since >= 0 && since < Round::kStops ? std::min((std::floor(60 * since) + 1) / 6, .95f) : 0; }

// A crooked line. Each step breaks all pieces in two. `shape` gives the rough way, which all strokes share, and `strike` the details.
struct Jag {
    std::vector<Point> at;
    float              span;

    Jag(Point from, Point to, uint32_t levels, uint32_t shape, uint32_t strike, float amplitude) : at((1uz << levels) + 1), span(std::max(std::hypot(to.x - from.x, to.y - from.y), .001f)) {
        static constexpr float kRough[]{ .55f, .8f, 1, 1.1f, 1.2f, 1.25f }, kSway[]{ .25f, .4f, .6f, 1, 1, 1 };
        const size_t           n = at.size() - 1;
        for (uint32_t level = 0; level < levels; ++level) {
            const size_t step  = n >> level;
            const float  reach = amplitude * kRough[level] / static_cast<float>(1u << level);
            const auto   stray = [&](size_t i, uint32_t salt) {
                const uint32_t key  = static_cast<uint32_t>(i) * 0x9E3779B1u ^ level * 0x85EBCA77u ^ salt;
                const float    fine = chance(strike ^ key, 0x51ED, -1, 1);
                return std::lerp(chance(shape ^ key, 0x2C1B, -1, 1), std::copysign(std::pow(std::abs(fine), .7f), fine), kSway[level]) * reach;
            };
            for (size_t a = 0, i = 0; a < n; a += step, ++i)
                at[a + step / 2] = { (at[a].x + at[a + step].x) / 2 + .22f * stray(i, 2), (at[a].y + at[a + step].y) / 2 + stray(i, 1) };
        }
        // Until here, the line goes from 0 along the x axis. Now it gets its place.
        const Point way = to - from;
        for (size_t i = 0; i <= n; ++i) {
            const float u = static_cast<float>(i) / static_cast<float>(n) + at[i].x, v = at[i].y;
            at[i] = { from.x + way.x * u - way.y * v, from.y + way.y * u + way.x * v };
        }
    }
    [[nodiscard]] float pieces() const { return static_cast<float>(at.size() - 1); }
    [[nodiscard]] Point point(float along) const {
        const size_t i = std::min(static_cast<size_t>(along), at.size() - 2);
        const float  u = clamp01(along - static_cast<float>(i));
        return { std::lerp(at[i].x, at[i + 1].x, u), std::lerp(at[i].y, at[i + 1].y, u) };
    }

    // A hot core with light around it, from the start of the line to `upto`.
    void draw(Lights & lights, const Tones & tones, float half_width, const Stroke & s, float upto) const {
        const auto halo = [&](float sigma, const Ink & light, float k) {
            // Round lights with this distance add up to an even line.
            for (float along = 0, step = 1.15f * sigma * pieces() / span; along <= pieces() * upto; along += step) lights.dot(point(along), sigma, light, k * 1.15f / 2.5066f);
        };
        const float all = s.core + s.glow;
        halo(12, tones.corona, .171f * all);
        halo(5.2f, tones.corona, .279f * all);
        halo(2.1f, mix(tones.core, tones.corona, .75f), .2f * all);
        const Ink    hot{ tones.core.r * s.core + tones.corona.r * s.glow, tones.core.g * s.core + tones.corona.g * s.glow, tones.core.b * s.core + tones.corona.b * s.glow };
        const size_t last = std::max(static_cast<size_t>(pieces() * upto + .5f), 1uz);
        for (size_t i = 0; i < last; ++i) lights.line(at[i], at[i + 1], half_width * (1 - .45f * (static_cast<float>(i) + .5f) / static_cast<float>(last)), hot, 1);
    }
};

constexpr float kEdge = .04f, kHalo = 4 * kEdge * kEdge;  // The width of the burning edge, and of its light, as parts of the way of the fire.
constexpr float kMargin = 40, kCorner = 16;                // The room for the shadow of the card, and its round corners.
constexpr float kBeside = 2;                                // The map has this added in the room beside the card.
// How far the fire is after `age` seconds, and when it passes a place.
float fire_front(float age) { return (1 - std::pow(1 - clamp01(age / Strike::kBurns), 1.35f)) * (1 + 2 * kEdge) - kEdge; }
float fire_passes(float at) { return Strike::kBurns * (1 - std::pow(1 - clamp01((at + kEdge) / (1 + 2 * kEdge)), 1 / 1.35f)); }

void draw_bolt(Lights & lights, const Tones & tones, Point from, Point to, uint32_t seed, uint32_t strike, const Stroke & s, float upto) {
    if (s.core + s.glow < .01f) return;
    const Jag main(from, to, 6, seed, strike, .3f);
    main.draw(lights, tones, 1.3f, s, upto);
    for (uint32_t b = 0, branches = 3 + static_cast<uint32_t>(chance(strike, 301) * 3); b < branches; ++b) {
        const uint32_t salt = 310 + 13 * b;
        const float    fork = .1f + .7f * std::pow(chance(strike, salt), 1.3f);
        if (upto <= fork) continue;
        const float turn = (chance(strike, salt + 1) < .5f ? -1.f : 1.f) * chance(strike, salt + 2, .35f, .85f), length = chance(strike, salt + 3, .12f, .34f) * (1 - .5f * fork), power = chance(strike, salt + 5, .4f, .65f);
        const Point way{ (to.x - from.x) * length, (to.y - from.y) * length }, start = main.point(fork * main.pieces());
        const Point end = start + Point{ std::cos(turn) * way.x - std::sin(turn) * way.y, std::sin(turn) * way.x + std::cos(turn) * way.y };
        Jag(start, end, 4, seed ^ salt, strike ^ salt, .34f).draw(lights, tones, .75f, { s.core * power, s.glow * power }, clamp01((upto - fork) / length));
    }
}

}  // namespace

Strike::Strike(const Round & r, float scale)
    : seed_(static_cast<uint32_t>(r.n) * 7919 + 13), strike_(r.strike), burst_(r.burst()), card_(r.size()), hit_(r.words.empty() ? r.words_at() : r.place(r.words.back())), place_(r.home),
      target_{ r.home.x + card_.w / 2 + (hit_.x - card_.w / 2) * kSwell, r.home.y + card_.h / 2 + (hit_.y - card_.h / 2) * kSwell }, scale_(scale * kSwell), w_(static_cast<int>((card_.w + 2 * kMargin) * scale_)),
      h_(static_cast<int>((card_.h + 2 * kMargin) * scale_)) {
    map_fire();
}

float Strike::glare(float now) const {
    if (const float along = leader(now - strike_); along > 0) return .25f + .2f * along;
    float most = 0;
    for (uint32_t k = 0; k < kStrokes; ++k) {
        const Stroke s = stroke_at(seed_, k, now - burst_);
        most           = std::max(most, s.core + .6f * s.glow);
    }
    return most;
}
void Strike::bolts(Lights & lights, const Look & c, float now, float clear) const {
    const Tones tones(c);
    if (const float along = leader(now - strike_); along > 0) return draw_bolt(lights, tones, kFrom, target_, seed_, scramble(seed_, 400), { 0, (.3f + .25f * along) * clear }, along);
    for (uint32_t k = 0; k < kStrokes; ++k) {
        const Stroke s = stroke_at(seed_, k, now - burst_);
        draw_bolt(lights, tones, kFrom, target_, seed_, scramble(seed_, 401 + k), { s.core * clear, s.glow * clear }, 1);
    }
}

// --- Fire -------------------------------------------------------------------------------------------------------

// The fire goes from the hit to the farthest corner. Clouds of four sizes make its edge ragged.
void Strike::map_fire() {
    const auto  width = static_cast<size_t>(w_), height = static_cast<size_t>(h_);
    const float far   = std::max(std::hypot(std::max(hit_.x, card_.w - hit_.x), std::max(hit_.y, card_.h - hit_.y)), 1.f);
    const auto  place = [this](size_t pixel) { return static_cast<float>(pixel) / scale_ - kMargin; };
    map_.assign(width * height, 0);
    for (size_t row = 0; row < height; ++row) {
        const std::span<float> spots(&map_[row * width], width);
        const float            y = place(row), down = square(y - hit_.y), corner_y = square(std::max({ kCorner - y, y - card_.h + kCorner, 0.f }));
        float                  zoom = .035f;
        for (Point move; uint32_t octave : { 0, 1, 2, 3 }) {
            add_noise(spots, { zoom * place(0) + move.x, zoom * y + move.y }, zoom / scale_, seed_ + octave, .5f / static_cast<float>(1u << octave));
            zoom *= 2.03f, move = { 2.03f * move.x + 17, 2.03f * move.y + 5 };
        }
        for (size_t i = 0; i < width; ++i) {
            const float x = place(i), corner_x = square(std::max({ kCorner - x, x - card_.w + kCorner, 0.f }));
            spots[i] = clamp01(.75f * std::sqrt(square(x - hit_.x) + down) / far + .25f * clamp01((spots[i] / .9375f - .2f) / .6f)) + (corner_x + corner_y > kCorner * kCorner ? kBeside : 0);
        }
    }
}

void Strike::fire(Pen & p, Point middle, float now) const {
    if (!p.ui.drawing()) return;
    const Look & c     = p.c;
    const Tones  tones(c);
    const float  age   = now - burst_, front = fire_front(age), live = (1 - smooth((age / kBurns - .85f) / .25f)) * (c.dark ? .3f : .15f);

    // These colors are light, multiplied by their alpha. Light adds to a dark page, and it is paint on a light one.
    const auto emit = [&](const Ink & l, float k) {
        const float peak = std::max({ l.r, l.g, l.b }), a = c.dark ? 0 : clamp01(1.6f * peak * k), part = c.dark ? k : .85f * a / peak;
        return Ink{ l.r * part, l.g * part, l.b * part, a };
    };
    const auto over = [](const Ink & top, const Ink & below) { return Ink{ top.r + below.r * (1 - top.a), top.g + below.g * (1 - top.a), top.b + below.b * (1 - top.a), top.a + below.a * (1 - top.a) }; };
    // The canvas mixes values. The result is the same as with light if the card is black, or white on a light page.
    const auto on_canvas = [&](const Ink & q) {
        const float left = value_of(1 - q.a), white = c.dark ? 0 : 1 - q.a, less = c.dark ? 0 : left;
        const float r = value_of(q.r + white) - less, g = value_of(q.g + white) - less, b = value_of(q.b + white) - less, a = 1 - left * (c.dark ? 1 - std::max({ r, g, b }) : 1);
        const auto  byte = [](float v) { return static_cast<uint32_t>(std::lround(255 * clamp01(v))); };
        return byte(r) | byte(g) << 8 | byte(b) << 16 | byte(a) << 24;
    };

    // All colors around the front of the fire: the first row beside the card, and the others on it, with weak to strong flames.
    constexpr size_t kLeads = 256, kFlames = 8;
    constexpr float  kReach = .25f, kSoft = .005f;
    const Ink        page = hud::ink(c.page), glow{ .8f * tones.corona.r, .8f * tones.corona.g, .8f * tones.corona.b }, hot{ 1.2f * tones.core.r, 1.2f * tones.core.g, 1.2f * tones.core.b };
    std::array<std::array<uint32_t, kLeads>, 1 + kFlames> colors;
    for (size_t flame = 0; flame <= kFlames; ++flame) {
        for (size_t i = 0; i < kLeads; ++i) {
            const float lead = ((static_cast<float>(i) + .5f) / kLeads * 2 - 1) * kReach;  // How far the fire still has to go to this place.
            const float keep = smooth(lead / (2 * kSoft) + .5f), rim = keep * (1 - smooth(lead / kEdge)), scorch = keep * (1 - smooth((lead - kEdge) / (2 * kEdge)));
            Ink         card;
            if (flame > 0) {
                const float soot = 1 - std::pow(1 - .8f * std::max(scorch - rim, 0.f), 2.2f), tint = soot * (c.dark ? .03f : .3f);
                card = over(emit(mix(glow, hot, square(square(rim))), 1.2f * rim * (.75f + .5f * (static_cast<float>(flame) - .5f) / kFlames)), { tones.corona.r * tint, tones.corona.g * tint, tones.corona.b * tint, soot });
            }
            colors[flame][i] = on_canvas(over(emit(tones.corona, std::exp(-square(lead) / kHalo) * live), mix(page, card, keep)));
        }
    }

    // The halo ends beside the card, as if the fire was farther away there.
    const auto distance = [this](int n, float size) {
        std::vector<float> out(static_cast<size_t>(n));
        for (size_t i = 0; i < out.size(); ++i) out[i] = std::max({ kMargin - static_cast<float>(i) / scale_, static_cast<float>(i) / scale_ - kMargin - size, 0.f }) * kHalo / 2.5f;
        return out;
    };
    const std::vector<float> away_x = distance(w_, card_.w), away_y = distance(h_, card_.h);
    std::vector<uint32_t>    pixels(map_.size());
    std::vector<float>       flames;
    for (size_t y = 0, i = 0; y < away_y.size(); ++y) {
        // The flames flicker in blocks of 4 pixels.
        if (y % 4 == 0) flames.assign(away_x.size() / 4 + 1, 1), add_noise(flames, { 9 * age, .18f * static_cast<float>(y) / scale_ }, .18f * 4 / scale_, 77, .999f * kFlames);
        for (size_t x = 0; x < away_x.size(); ++x, ++i) {
            const bool beside = map_[i] >= kBeside;
            float      lead   = map_[i] - (beside ? kBeside : 0) - front;
            if (lead >= kReach) continue;
            if (beside) lead = std::copysign(std::sqrt(square(lead) + away_x[x] + away_y[y]), lead);
            pixels[i] = colors[beside ? 0 : static_cast<size_t>(flames[x / 4])][static_cast<size_t>(std::clamp((lead / kReach + 1) * kLeads / 2, 0.f, kLeads - 1.f))];
        }
    }
    p.pixels({ middle.x - (card_.w / 2 + kMargin) * kSwell, middle.y - (card_.h / 2 + kMargin) * kSwell }, ui::Image::from_rgba(pixels, w_));
}

void Strike::ash(Lights & lights, const Look & c, float now, float clear) const {
    const float age = now - burst_;
    if (age < 0) return;
    const Tones tones(c);
    const Color gray = c.dark ? c.faint : c.muted;
    // Cold ash is gray, and a hot speck glows.
    const auto speck = [&](Point at, float radius, float heat, float alpha) {
        if (alpha <= .01f) return;
        const float r   = std::max(radius, .3f);
        const Ink   hot = mix(tones.corona, tones.core, heat * heat);
        lights.add({ at, r, 0, hud::fade(hud::ink(gray), light_like(c.page, gray, (c.dark ? .85f : .8f) * (1 - heat) * alpha)) });
        if (heat <= .02f) return;
        lights.disc(at, r, hot, 1.2f * heat * alpha);
        lights.dot(at, .866f * r, hot, .5f * heat * alpha);
    };
    for (uint32_t i = 0; i < 150; ++i) {
        const Point at{ chance(seed_ ^ 0xA5, 3 * i) * card_.w, chance(seed_ ^ 0xA5, 3 * i + 1) * card_.h };
        const auto  pixel = [this](float v) { return static_cast<size_t>((v + kMargin) * scale_); };
        const float t = age - fire_passes(std::fmod(map_[pixel(at.y) * static_cast<size_t>(w_) + pixel(at.x)], kBeside)), life = chance(seed_, 7 * i + 2, .6f, 1.3f);
        if (t < 0 || t >= life) continue;
        const float away = std::max(std::hypot(at.x - hit_.x, at.y - hit_.y), 1.f), push = chance(seed_, 7 * i + 3, 15, 60), size = chance(seed_, 7 * i + 6);
        const Point speed{ (at.x - hit_.x) / away * push + chance(seed_, 7 * i + 4, -25, 25), (at.y - hit_.y) / away * push - chance(seed_, 7 * i + 5, 30, 110) };
        const Point from{ place_.x + card_.w / 2 + (at.x - card_.w / 2) * kSwell, place_.y + card_.h / 2 + (at.y - card_.h / 2) * kSwell };
        speck(thrown(from, speed, t, 1.4f, -50), std::lerp(.8f, 2.2f, size * size) * (1 - .3f * t / life), std::exp(-t / .16f), (1 - smooth((t / life - .45f) / .55f)) * clear);
    }
    const float back = std::atan2(target_.y - kFrom.y, target_.x - kFrom.x);
    for (uint32_t i = 0; i < 26; ++i) {
        const uint32_t seed = seed_ ^ 0x5A;
        const float    u    = age / chance(seed, 5 * i, .2f, .55f), angle = back + chance(seed, 5 * i + 1, -1.7f, 1.7f), speed = chance(seed, 5 * i + 2, 260, 900);
        if (u < 1) speck(thrown(target_, { std::cos(angle) * speed, std::sin(angle) * speed }, age, 4.2f, 380), chance(seed, 5 * i + 3, .8f, 1.5f), 1 - smooth((u - .4f) / .6f), (1 - smooth((u - .6f) / .4f)) * clear);
    }
}

}  // namespace cex::guide
