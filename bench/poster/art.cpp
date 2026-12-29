// Draws the art behind the table of poster.py: a golden grail with holy light for Cex, and blood, horns, and fire for Blood Hex.
// A path tracer for distance fields, on half of the cores. Usage: art OUT.ppm SAMPLES [SCALE]
//
// One unit is 100 pixels of the poster. x goes to the right, y goes up (so `h = -y` goes down as the table does), z comes to the viewer.
#include "trace.hpp"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <random>

constexpr float W = 17.6f, H = 22.08f;
constexpr float kTilt = .13f, kFront = 3.3f;  // The view looks down a little. Points at z = kFront have their place of the poster.
constexpr float C = 13.87f, D = 8.82f;        // The middle of the grail and of the horns.

// --- The profile of the grail: a distance field in (radius, h) ---
static const std::vector<P> kCup = [] {  // The middle of the wall of the cup, as a smooth curve.
    const P q[] = { P{ 3.51f, 2.3f }, P{ 3.5f, 2.44f }, P{ 3.42f, 2.85f }, P{ 3.38f, 3.3f }, P{ 3.36f, 4 }, P{ 3.36f, 12 }, P{ 3.35f, 16.4f }, P{ 3.29f, 17.3f }, P{ 3.1f, 17.95f }, P{ 2.7f, 18.46f }, P{ 2.08f, 18.83f }, P{ 1.3f, 19.05f }, P{ .5f, 19.14f }, P{ 0, 19.15f }, P{ -.5f, 19.14f } };
    std::vector<P> out;
    for (size_t i = 1; i + 2 < std::size(q); ++i)
        for (int k = 0; k < 8; ++k) {
            const float t = float(k) / 8;
            out.push_back(.5f * (2 * q[i] + (q[i + 1] - q[i - 1]) * t + (2 * q[i - 1] - 5 * q[i] + 4 * q[i + 1] - q[i + 2]) * (t * t) + (3 * q[i] - q[i - 1] - 3 * q[i + 1] + q[i + 2]) * (t * t * t)));
        }
    out.push_back(P{ 0, 19.15f });
    return out;
}();
static bool inside(float r, float h) {
    static const std::vector<float> radius = [] {
        std::vector<float> all(2000, -1.f);
        for (size_t k = 1; k < kCup.size(); ++k)
            for (float y = kCup[k - 1].y; y <= kCup[k].y; y += .005f) all[size_t(y * 100)] = mix(kCup[k - 1].x, kCup[k].x, (y - kCup[k - 1].y) / (kCup[k].y - kCup[k - 1].y));
        return all;
    }();
    return h > 2.44f && h < 19.14f && r < radius[size_t(h * 100)];
}
struct Profile {
    static constexpr float kStep = .01f, kTop = 1.5f;
    static constexpr int   kW = 430, kH = 2110;
    std::vector<float> d = std::vector<float>(size_t(kW * kH));
    Profile() {
        std::vector<P> foot{ P{ 0, 20.2f } };
        for (int i = 0; i <= 24; ++i) { const float t = float(i) / 24; foot.push_back(P{ .34f + 2.05f * std::pow(t, 2.4f), 20.2f + 1.12f * t }); }
        for (const P q : { P{ 2.62f, 21.36f }, P{ 2.7f, 21.46f }, P{ 2.7f, 21.6f }, P{ 2.6f, 21.68f }, P{ 0, 21.68f } }) foot.push_back(q);
        for (int j = 0; j < kH; ++j)
            for (int i = 0; i < kW; ++i) {
                const P p{ i * kStep, kTop + j * kStep };
                float   v = 1e9f;
                for (size_t k = 1; k < kCup.size(); ++k) v = std::min(v, segment(p, kCup[k - 1], kCup[k]) - .075f);
                v = smin(v, segment(p, P{ 0, 19.1f }, P{ 0, 20.4f }) - .34f, .25f);
                v = smin(v, simd_length(P{ p.x / .98f, (p.y - 19.72f) / .33f }) > 1e-4f ? (simd_length(P{ p.x / .98f, (p.y - 19.72f) / .33f }) - 1) * .33f : -.33f, .06f);
                v = smin(v, polygon(p, foot), .05f);
                for (const P ring : { P{ .44f, 19.3f }, P{ .44f, 20.16f }, P{ 2.42f, 21.28f } }) v = std::min(v, simd_length(p - ring) - .07f);
                d[size_t(j * kW + i)] = v;
            }
    }
    float operator()(float r, float h) const {
        const float x = std::clamp(r / kStep, 0.f, float(kW - 2)), y = std::clamp((h - kTop) / kStep, 0.f, float(kH - 2));
        const int   i = int(x), j = int(y);
        const float *q = &d[size_t(j * kW + i)];
        return mix(mix(q[0], q[1], x - i), mix(q[kW], q[kW + 1], x - i), y - j);
    }
};
static const Profile profile;

// --- The scene ---
enum Mat { gold, enamel, ruby, sapphire, blood, horn, ember, host };
struct Near { float d = 1e9f; Mat m = gold; void operator()(float x, Mat y) { if (x < d) d = x, m = y; } };

static float box(float x, float y, float hx, float hy, float r) {
    const P q{ std::fabs(x) - hx + r, std::fabs(y) - hy + r };
    return std::min(std::max(q.x, q.y), 0.f) + simd_length(simd_max(q, P{ 0, 0 })) - r;
}
constexpr float kWinTop = 3.62f, kWinEnd = 17.32f, kWinHalf = 3.06f;
static float window_(float x, float screen_h) { return box(x, screen_h - (kWinTop + kWinEnd) / 2, kWinHalf, (kWinEnd - kWinTop) / 2, 1.15f); }
static void grail(V p, Near & near) {
    const float x = p.x - C, h = -p.y, r = std::hypot(x, p.z);
    const float far = std::max({ r - 3.75f, .1f - h, h - 21.9f });
    if (far > .35f) return near(far, gold);
    const float a = std::atan2(x, p.z);
    float       d = profile(r, h);
    const float c = d + .075f;  // From the middle of the wall.
    // Long leaves on the bowl and on the foot.
    const bool in = inside(r, h);
    if (!in) d -= .1f * std::sqrt(std::fabs(std::sin(a * 9)) + .001f) * step_(17.2f, 17.7f, h) * (1 - step_(18.9f, 19.1f, h)) * step_(.6f, 1.2f, r);
    d -= .07f * std::sqrt(std::fabs(std::sin(a * 8)) + .001f) * step_(20.6f, 20.9f, h) * (1 - step_(21.2f, 21.3f, h));
    d -= .04f * std::fabs(std::sin(a * 6)) * bell((h - 19.72f) / .25f);
    if (p.z > 0) {
        const float s = h + kTilt * (p.z - kFront), w = window_(x, s);
        d = std::max(d, -w);
        near(std::hypot(w, c) - .1f, gold);
        near(std::hypot(w - .16f, c - .06f) - .035f, gold);
        if (std::fabs(x) > kWinHalf - .4f && s > kWinTop + 1.1f && s < kWinEnd - 1.1f) {  // Pearls and stones on the frame.
            const float y = s - std::round(s / .3f) * .3f;
            near(simd_length(V{ w + .02f, c - .07f, y }) - .07f, gold);
        }
    }
    // Inside, the wall is dark, so that the numbers are easy to read.
    near(d, in && h > 3.2f ? enamel : gold);
    // The band below the rim.
    if (h < 3.8f && h > 2.1f) {
        for (const P ring : { P{ 3.565f, 2.56f }, P{ 3.44f, 3.34f } }) near(simd_length(V{ r - ring.x, h - ring.y, fold(a, 96) * ring.x }) - .072f, gold);
        const int   n = int(std::round(a / (2 * kPi / 24)));
        const float t = fold(a, 24) * 3.5f;
        near(simd_length(V{ (r - 3.47f) / .55f, (h - 2.95f) / 1.f, t / 1.25f }) * .55f - .1f, n % 2 ? ruby : sapphire);
        near(std::hypot(std::hypot((h - 2.95f), t / 1.25f) - .2f, r - 3.5f) - .032f, gold);
    }
    if (h > 19.2f && h < 20.3f) {
        const float t = fold(a + kPi / 12, 12) * .95f;
        near(simd_length(V{ r - 1.0f, h - 19.72f, t }) - .13f, ruby);
    }
    if (h > 20.9f) near(simd_length(V{ r - 2.68f, h - 21.53f, fold(a, 64) * 2.68f }) - .062f, gold);
}

struct Drip { float x, from, to, r; };
static const std::vector<Drip> kDrips = [] {
    std::vector<Drip> out{ { 7.52f, 4.99f, 12.9f, .062f }, { 7.7f, 4.99f, 7.7f, .045f }, { 9.98f, 4.99f, 6.6f, .042f }, { 10.12f, 4.99f, 10.2f, .06f } };
    const float more[][2] = { { 7.9f, .5f }, { 8.12f, .22f }, { 8.36f, .42f }, { 8.62f, .26f }, { 8.86f, .5f }, { 9.12f, .2f }, { 9.36f, .38f }, { 9.6f, .24f }, { 9.8f, .56f } };
    for (const auto & m : more) out.push_back({ m[0], 4.99f, 4.99f + m[1], .04f });
    return out;
}();
static const std::vector<simd_float4> kHorn = [] {  // Points of the right horn from the middle: x, h, z, radius.
    const V a{ .5f, 3.2f, .15f }, b{ 1.45f, 3.45f, .1f }, c{ 1.55f, 2.0f, .45f }, d{ .78f, 1.02f, .8f };
    std::vector<simd_float4> out;
    for (int i = 0; i <= 18; ++i) {
        const float t = float(i) / 18, u = 1 - t;
        const V     p = a * (u * u * u) + b * (3 * u * u * t) + c * (3 * u * t * t) + d * (t * t * t);
        out.push_back(simd_float4{ p.x, p.y, p.z, .27f * std::pow(1 - t, .8f) + .01f });
    }
    return out;
}();

static void hell(V p, Near & near) {
    const float x = p.x - D, h = -p.y;
    const float far = std::max({ std::fabs(x) - 2.3f, .4f - h, h - 14.6f, std::fabs(p.z - .4f) - 1.1f });
    if (far > .35f) return near(far, horn);
    if (h < 4.5f) {
        const float ax = std::fabs(x);
        float d = 1e9f, along = 0;
        for (size_t i = 1; i < kHorn.size(); ++i) {
            const V a = kHorn[i - 1].xyz, b = kHorn[i].xyz, q = V{ ax, h, p.z } - a, v = b - a;
            const float t = sat(simd_dot(q, v) / simd_dot(v, v)), e = simd_length(q - v * t) - mix(kHorn[i - 1].w, kHorn[i].w, t);
            if (e < d) d = e, along = (float(i) - 1 + t) / 18;
        }
        near(d + .022f * std::sin(along * 95) * (1 - along) + .02f * noise(p * 5), horn);
        // The seal between the horns: three hexagons.
        const float hx = x, hy = h - 2.82f;
        for (int i = 0; i < 3; ++i) near(std::hypot(std::max(std::fabs(hexagon(hx, hy, .56f - .18f * float(i))) - .03f, 0.f), std::max(std::fabs(p.z - .62f) - .05f, 0.f)) - .026f, i == 1 ? blood : ember);
        near(std::max(hexagon(hx, hy, .54f), std::fabs(p.z - .45f) - .08f), horn);
    }
    if (h > 4.5f) {
        float d = std::hypot(std::max(std::fabs(x) - 1.3f, 0.f), h - 4.99f, p.z - .5f) - .06f - .03f * noise(V{ p.x * 4, 0, 0 });
        for (const Drip & q : kDrips) {
            if (std::fabs(p.x - q.x) > .5f) continue;
            const float t = sat((h - q.from) / (q.to - q.from)), wave = .02f * std::sin(h * 3 + q.x * 9);
            const float s = std::hypot(p.x - q.x - wave, h - mix(q.from, q.to, t), p.z - .5f);
            d = smin(d, s - q.r * mix(1.25f, .55f, t), .1f);
            d = smin(d, simd_length(V{ p.x - q.x - .02f * std::sin(q.to * 3 + q.x * 9), (h - q.to) * .8f, p.z - .5f }) - q.r * 1.45f, .05f);
        }
        near(d, blood);
    }
}
static Near scene(V p) {
    Near near;
    grail(p, near), hell(p, near);
    // The host: a hexagon of light above the grail.
    const float x = p.x - C, h = -p.y - 1.46f;
    if (std::fabs(x) < 1.4f && std::fabs(h) < 1.4f) {
        near(std::hypot(std::max(std::fabs(hexagon(x, h, .6f)) - .05f, 0.f), std::max(std::fabs(p.z - .2f) - .05f, 0.f)) - .035f, host);
        near(std::hypot(std::max(std::fabs(hexagon(x, h, .3f)) - .035f, 0.f), std::max(std::fabs(p.z - .2f) - .05f, 0.f)) - .03f, host);
    } else {
        near(std::max(simd_length(V{ x, h, p.z - .2f }) - .9f, .3f), host);
    }
    return near;
}

// --- Light ---
static V sky(V d) {
    const auto lobe = [&](V to, float wide, V color) { return color * std::exp((simd_dot(d, simd_normalize(to)) - 1) / wide); };
    V          c = V{ .018f, .016f, .02f };
    c += lobe(V{ .25f, .95f, .35f }, .12f, V{ 1.f, .86f, .6f } * 9);    // From heaven.
    c += lobe(V{ -1, -.15f, .5f }, .1f, V{ 1.f, .1f, .03f } * 5);       // From the fire.
    c += lobe(V{ 1, .25f, .15f }, .07f, V{ 1.f, .9f, .72f } * 5);       // A window at the right.
    c += lobe(V{ -.55f, .35f, 1 }, .03f, V{ 1.f, .93f, .82f } * 4.5f);  // Lamps in front, for the shine.
    c += lobe(V{ .5f, .1f, 1 }, .02f, V{ 1.f, .93f, .82f } * 3);
    c += lobe(V{ 0, -1, .3f }, .2f, V{ .8f, .4f, .12f } * .5f);
    return c;
}

static V normal(V p) {
    const float e = .0015f;
    V           n{};
    for (const V k : { V{ 1, -1, -1 }, V{ -1, -1, 1 }, V{ -1, 1, -1 }, V{ 1, 1, 1 } }) n += k * scene(p + k * e).d;
    return simd_normalize(n);
}
static bool march(V o, V d, float from, float & t, Mat & m) {
    t = from;
    for (int i = 0; i < 220 && t < 16; ++i) {
        const Near n = scene(o + d * t);
        if (n.d < .0012f) return m = n.m, true;
        t += n.d * .82f;
    }
    return false;
}
struct Sample { V c; float alpha; };
static Sample trace(V o, V d, Rng & g) {
    V    out{}, weight{ 1, 1, 1 };
    bool hit = false;
    for (int bounce = 0; bounce < 5; ++bounce) {
        float t;
        Mat   m;
        if (!march(o, d, bounce ? .006f : 0, t, m)) {
            if (bounce) out += weight * sky(d);
            break;
        }
        hit         = true;
        const V p   = o + d * t;
        V       n   = normal(p);
        const V v   = -d;
        if (m == ember) out += weight * V{ 1.f, .045f, .02f } * 2.2f;
        if (m == host) out += weight * V{ 1.f, .74f, .33f } * 2.7f;
        if (m == gold) n = simd_normalize(n + .07f * V{ noise(p * 14) - .5f, noise(p * 14 + 31) - .5f, noise(p * 14 + 77) - .5f } + .05f * V{ fbm(p * 3) - .5f, fbm(p * 3 + 9) - .5f, 0 });
        if (simd_dot(n, v) < .02f) n = simd_normalize(n + v * (.02f - simd_dot(n, v)));
        const float rough = m == gold ? .1f + .13f * noise(p * 2.3f) : m == horn ? .34f : m == enamel ? .45f : .07f;
        const V     h     = facet(v, n, rough * rough + .002f, g);
        const float f     = std::pow(1 - sat(simd_dot(v, h)), 5.f);
        if (m == gold) {
            const V base{ 1.f, .705f, .285f };
            weight *= base + (1 - base) * f;
            d = simd_reflect(d, h);
        } else {
            const float base = m == ruby || m == sapphire ? .09f : m == blood ? .055f : m == enamel ? .015f : .04f, shine = base + (1 - base) * f;
            if (g() < shine * .9f + .05f) {
                weight *= shine / (shine * .9f + .05f), d = simd_reflect(d, h);
            } else {
                const V color = m == ruby ? V{ .75f, .02f, .03f } : m == sapphire ? V{ .03f, .1f, .8f } : m == blood ? V{ .27f, .002f, .003f } : m == horn ? mix(V{ .09f, .05f, .035f }, V{ .3f, .2f, .12f }, noise(p * 6)) : m == enamel ? V{ .022f, .015f, .009f } : V{ .3f, .1f, .03f };
                weight *= color * ((1 - shine) / (1 - shine * .9f - .05f));
                V a, b;
                basis(n, a, b);
                const float r = std::sqrt(g()), q = 2 * kPi * g();
                d = simd_normalize(a * (r * std::cos(q)) + b * (r * std::sin(q)) + n * std::sqrt(std::max(0.f, 1 - r * r)));
            }
        }
        if (simd_dot(d, n) < 0) break;
        o = p + n * .004f;
    }
    return { simd_min(out, V{ 7, 7, 7 }), hit ? 1.f : 0.f };
}

// --- The background: stone, rust, fire, embers, and rays ---
struct Spark { float x, h, r; V c; };
static const std::vector<Spark> kSparks = [] {
    std::mt19937 g(5);
    const auto   u = [&](float a, float b) { return std::uniform_real_distribution<float>(a, b)(g); };
    std::vector<Spark> out;
    for (int i = 0; i < 230; ++i) { const float k = std::pow(u(0, 1), 1.7f); out.push_back({ 8.85f + u(-1.6f, 1.6f) * (.55f + .6f * k), 21.8f - 17.5f * (1 - k) * u(.2f, 1), u(.006f, .017f), V{ 1.f, u(.2f, .45f), .06f } * u(.4f, 2.f) }); if (const Spark & e = out.back(); e.h < 17.2f && e.x > 7.75f && e.x < 9.95f) out.back().c *= .28f; }
    for (int i = 0; i < 130; ++i) out.push_back({ C + u(-3.7f, 3.7f), u(.1f, 3) * u(.3f, 1), u(.006f, .02f), V{ 1.f, .84f, .5f } * u(.3f, 1.9f) });
    return out;
}();
static V background(float x, float h) {
    const float stone = fbm(V{ x * .7f, h * .7f, 3 }), grain = fbm(V{ x * 5, h * 5, 8 }, 3);
    V           c     = V{ .0125f, .0118f, .0135f } * (.55f + 1.1f * stone + .35f * grain);
    // Rust: old iron at the left.
    const float iron = step_(4.5f, 6.2f, x) * (1 - step_(6.9f, 7.45f, x)) * step_(3.2f, 5, h) * (1 - step_(16.6f, 18.5f, h));
    const float patch = step_(.47f, .56f, fbm(V{ x * 1.9f, h * 1.6f, 21 }, 6)), pits = step_(.62f, .35f, fbm(V{ x * 11, h * 11, 33 }, 4));
    c += mix(V{ .020f, .013f, .011f }, mix(V{ .10f, .034f, .010f }, V{ .042f, .015f, .008f }, pits), patch) * iron * (.45f + .75f * grain);
    // Hell: red haze, then fire from below.
    const float side = bell((x - 8.82f) / 1.2f), smoke = fbm(V{ x * .9f, h * .45f, 40 + .3f * fbm(V{ x, h, 2 }) });
    c += V{ .42f, .018f, .008f } * side * (.05f + .16f * step_(3, 0, std::fabs(h - 2.6f)) + .32f * step_(11, 21, h)) * (.35f + 1.3f * smoke * smoke * 1.8f);
    const float wide = bell((x - 8.85f) / (1.05f + .16f * std::max(0.f, h - 16.5f))), warp = fbm(V{ x * 1.5f, h * .8f, 60 }, 4) - .5f;
    const float fire = sat((h - 17.0f) / 5.f + .95f * (fbm(V{ x * 2.1f + warp * 1.6f, h * .85f + warp, 71 }) - .52f)) * wide;
    c += V{ 1.5f, .2f, .025f } * std::pow(fire, 1.8f) + V{ 1.5f, .75f, .14f } * std::pow(fire, 4.8f) * 1.1f;
    // Heaven: rays from the host.
    const float dx = x - C, dy = 1.06f - h, far = std::hypot(dx, dy), a = std::atan2(dx, dy);
    const float beam = std::pow(fbm(V{ a * 5.5f + 40, 0, 11 }, 4) * 1.15f, 3.f) * 1.5f + .4f * std::pow(noise(V{ a * 22 + 90, 0, 5 }), 3.f);
    const float high = 1 - step_(2.2f, 5.6f, h) * .82f;
    c += V{ 1.f, .7f, .3f } * (beam * .5f * std::exp(-far / 3.4f) + .75f * std::exp(-far * 1.5f)) * high;
    c += V{ 1.f, .7f, .3f } * .05f * bell(dx / 4.4f) * bell((h - 9) / 13);
    for (const Spark & s : kSparks) {
        const float q = (x - s.x) * (x - s.x) + (h - s.h) * (h - s.h);
        if (q < .09f) c += s.c * (std::exp(-q / (s.r * s.r)) + .07f * std::exp(-q / (s.r * s.r * 22)));
    }
    return c;
}

// --- The picture ---
int main(int argc, char ** argv) {
    const int   samples = argc > 2 ? std::atoi(argv[2]) : 16;
    const float scale   = argc > 3 ? std::strtof(argv[3], nullptr) : 1;
    const int   w = int(std::lround(W * 100 * scale)), h = int(std::lround(H * 100 * scale));
    const float unit = 1 / (100 * scale);
    const auto  start = std::chrono::steady_clock::now();
    std::vector<V>     image(size_t(w * h)), glow(size_t(w * h));
    const V            view = simd_normalize(V{ 0, -kTilt, -1 });
    const int          grid = std::max(1, int(std::lround(std::sqrt(float(samples)))));
    parallel(h, [&](int j) {
        for (int i = 0; i < w; ++i) {
            Rng   g{ uint64_t(j * w + i + 1) * 0x9E3779B97F4A7C15ull };
            V     sum{};
            float alpha = 0;
            for (int k = 0; k < grid * grid; ++k) {
                const float x = (float(i) + (float(k % grid) + g()) / float(grid)) * unit, y = (float(j) + (float(k / grid) + g()) / float(grid)) * unit;
                if (x < 6.4f) continue;
                const Sample s = trace(V{ x, -y + kTilt * (6 - kFront), 6 }, view, g);
                sum += s.c, alpha += s.alpha;
            }
            sum /= float(grid * grid), alpha /= float(grid * grid);
            const float x = (float(i) + .5f) * unit, y = (float(j) + .5f) * unit;
            image[size_t(j * w + i)] = background(x, y) * (1 - alpha) + sum;
            const bool in_grail = x > 10;
            glow[size_t(j * w + i)] = in_grail ? V{ 1.f, .6f, .2f } * alpha * (window_(x - C, y) < 0 ? 0.f : 1.f) : V{ .9f, .03f, .015f } * alpha;
        }
    });
    // Bright parts shine into their surroundings. The grail and the blood have a glow of their own.
    std::vector<V> bright(image.size());
    for (size_t i = 0; i < image.size(); ++i) bright[i] = simd_max(image[i] - .75f, V{});
    const auto near = blur(bright, w, h, std::max(1, int(6 * scale))), wide = blur(bright, w, h, std::max(1, int(34 * scale))), halo = blur(glow, w, h, std::max(1, int(46 * scale)));
    FILE * const f = std::fopen(argv[1], "wb");
    std::fprintf(f, "P6\n%d %d\n255\n", w, h);
    std::vector<unsigned char> row(size_t(w * 3));
    for (int j = 0; j < h; ++j) {
        for (int i = 0; i < w; ++i) {
            const size_t k = size_t(j * w + i);
            const float  x = (float(i) + .5f) * unit, y = (float(j) + .5f) * unit;
            const float  in = step_(.05f, -.25f, window_(x - C, y)), inside = 1 - .7f * in;
            V c = image[k] + near[k] * .3f + wide[k] * .55f + halo[k] * .115f * inside;
            c += V{ 1.f, .62f, .22f } * in * (.034f * std::exp(-(y - 3.5f) / 2.6f) + .008f) * (.5f + fbm(V{ (x - C) * 1.4f, y * .35f, 5 }));
            c *= 1 - .38f * step_(.55f, 1.25f, std::hypot((x / W - .55f) * 1.1f, y / H - .5f) * 1.6f);
            const float dust = (hash(i, j, 1) - .5f) * .006f;
            for (int b = 0; b < 3; ++b) row[size_t(i * 3 + b)] = static_cast<unsigned char>(std::lround(255 * sat(std::pow(film(c[b]), 1 / 2.2f) + dust)));
        }
        std::fwrite(row.data(), 1, row.size(), f);
    }
    std::fclose(f);
    std::printf("%d x %d, %d samples, %.1f s\n", w, h, grid * grid, std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count());
}
