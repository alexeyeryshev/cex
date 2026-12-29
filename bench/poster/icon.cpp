// Draws the icon of the app: a golden grail with rubies and sapphires, and a hexagon of light above it, on a dark plate.
// Usage: icon PLATE.png OUT.png [SAMPLES]     The plate gives the shape and the shadow. icon.sh makes all files of the app with it.
//
// One unit is a quarter of the width of the plate. (0, 0) is its middle, y goes up, and z comes to the viewer.
#include "trace.hpp"

#include <CoreGraphics/CoreGraphics.h>
#include <ImageIO/ImageIO.h>
#include <cstdio>
#include <cstdlib>
#include <string>

constexpr int   kSize = 512, kFine = 2;       // The size of the picture, and the smaller pixels of the path tracer.
constexpr float kUnit = 103, kTilt = .25f;    // Pixels for each unit. The view looks down a little.
constexpr V     kLight{ 0, .98f, .02f };      // The middle of the hexagon.

// --- The shape of the grail: a distance field in (radius, y) ---
struct Profile {
    static constexpr float kStep = .005f, kLow = -1.75f;
    static constexpr int   kW = 240, kH = 490;
    std::vector<float>     d = std::vector<float>(size_t(kW * kH));

    Profile() {
        const P        wall[] = { P{ 1.06f, .50f }, P{ 1.0f, .35f }, P{ .965f, .2f }, P{ .95f, .02f }, P{ .91f, -.22f }, P{ .80f, -.44f }, P{ .58f, -.61f }, P{ .3f, -.70f }, P{ 0, -.73f }, P{ -.3f, -.70f } };
        std::vector<P> cup, foot{ P{ 0, -.95f } };
        for (size_t i = 1; i + 2 < std::size(wall); ++i)
            for (int k = 0; k <= 8; ++k) {
                const float t = float(k) / 8;
                const P *   q = &wall[i];
                cup.push_back(.5f * (2 * q[0] + (q[1] - q[-1]) * t + (2 * q[-1] - 5 * q[0] + 4 * q[1] - q[2]) * (t * t) + (3 * q[0] - q[-1] - 3 * q[1] + q[2]) * (t * t * t)));
            }
        for (int i = 0; i <= 24; ++i) { const float t = float(i) / 24; foot.push_back(P{ .13f + .57f * std::pow(t, 2.1f), -1.0f - .37f * t }); }
        for (const P q : { P{ .78f, -1.385f }, P{ .8f, -1.42f }, P{ .8f, -1.48f }, P{ .77f, -1.51f }, P{ 0, -1.51f } }) foot.push_back(q);
        for (int j = 0; j < kH; ++j)
            for (int i = 0; i < kW; ++i) {
                const P p{ float(i) * kStep, kLow + float(j) * kStep };
                float   v = 1e9f;
                for (size_t k = 1; k < cup.size(); ++k) v = std::min(v, segment(p, cup[k - 1], cup[k]) - .042f);
                v = smin(v, segment(p, P{ 0, -.7f }, P{ 0, -1.05f }) - .12f, .16f);
                const P knob{ p.x / .27f, (p.y + .885f) / .105f };
                v = smin(v, (simd_length(knob) - 1) * .105f, .03f);
                v = smin(v, polygon(p, foot), .05f);
                d[size_t(j * kW + i)] = v;
            }
    }
    float operator()(float r, float y) const {
        const float   x = std::clamp(r / kStep, 0.f, float(kW - 2)), v = std::clamp((y - kLow) / kStep, 0.f, float(kH - 2));
        const int     i = int(x), j = int(v);
        const float * q = &d[size_t(j * kW + i)];
        return mix(mix(q[0], q[1], x - float(i)), mix(q[kW], q[kW + 1], x - float(i)), v - float(j));
    }
};
static const Profile profile;

// --- The scene ---
enum Mat { gold, ruby, sapphire, light };
struct Near { float d = 1e9f; Mat m = gold; void operator()(float x, Mat y) { if (x < d) d = x, m = y; } };

static Near scene(V p) {
    Near        near;
    const float r = std::hypot(p.x, p.z), y = p.y, a = std::atan2(p.x, p.z);
    if (const float far = std::max({ r - 1.12f, y - .42f, -1.6f - y }); far > .2f) near(far, gold);
    else {
        float d = profile(r, y);
        // Long leaves on the bowl and on the foot.
        d -= .035f * std::sqrt(std::fabs(std::sin(a * 7)) + .001f) * step_(-.12f, -.3f, y) * (1 - step_(-.6f, -.7f, y)) * step_(.2f, .4f, r);
        d -= .030f * std::sqrt(std::fabs(std::sin(a * 6)) + .001f) * step_(-1.06f, -1.16f, y) * (1 - step_(-1.33f, -1.38f, y));
        near(d * .9f, gold);
        if (y > -.2f) {  // The band below the rim.
            for (const P ring : { P{ 1.012f, .275f }, P{ .982f, -.075f } }) near(simd_length(V{ r - ring.x, y - ring.y, fold(a, 72) * ring.x }) - .034f, gold);
            const int   n = int(std::round(a / (2 * kPi / 14)));
            const float t = fold(a, 14) * .99f;
            near(std::max((simd_length(V{ (r - .97f) / .085f, (y - .1f) / .105f, t / .105f }) - 1) * .07f, .97f - r), n % 2 ? sapphire : ruby);
            near(std::hypot(std::hypot(y - .1f, t) - .118f, r - .99f) - .02f, gold);
        }
        if (y < -.75f) {
            near(simd_length(V{ (r - .265f) / .6f, y + .885f, fold(a + kPi / 6, 6) * .27f }) * .7f - .036f, ruby);
            near(simd_length(V{ r - .79f, y + 1.385f, fold(a, 56) * .79f }) - .032f, gold);
        }
    }
    const float x = p.x - kLight.x, h = y - kLight.y, z = std::max(std::fabs(p.z - kLight.z) - .03f, 0.f);
    near(std::hypot(std::max(std::fabs(hexagon(x, h, .47f)) - .045f, 0.f), z) - .03f, light);
    near(std::hypot(std::max(std::fabs(hexagon(x, h, .215f)) - .025f, 0.f), z) - .025f, light);
    return near;
}
static V sky(V d) {  // A dark room with a few soft lamps.
    const auto lobe = [&](V to, float wide, V color) { return color * std::exp((simd_dot(d, simd_normalize(to)) - 1) / wide); };
    V          c = V{ .05f, .034f, .02f };
    c += lobe(V{ .1f, 1, .3f }, .10f, V{ 1.f, .84f, .56f } * 5.f);
    c += lobe(V{ -1, .15f, .55f }, .05f, V{ 1.f, .8f, .5f } * 3.6f);
    c += lobe(V{ 1, .35f, .25f }, .05f, V{ 1.f, .78f, .48f } * 3.4f);
    c += lobe(V{ -.45f, .5f, 1 }, .035f, V{ 1.f, .94f, .84f } * 4.2f);
    c += lobe(V{ .1f, -.7f, .7f }, .12f, V{ 1.f, .5f, .16f } * .55f);
    return c;
}

static V slope(V p) {
    const float e = .0012f;
    V           n{};
    for (const V k : { V{ 1, -1, -1 }, V{ -1, -1, 1 }, V{ -1, 1, -1 }, V{ 1, 1, 1 } }) n += k * scene(p + k * e).d;
    return simd_normalize(n);
}
static bool march(V o, V d, float from, float & t, Mat & m) {
    t = from;
    for (int i = 0; i < 200 && t < 8; ++i) {
        const Near n = scene(o + d * t);
        if (n.d < .0009f) return m = n.m, true;
        t += n.d * .8f;
    }
    return false;
}
struct Sample { V c; float alpha; };
static Sample trace(V o, V d, Rng & g) {
    V    out{}, weight{ 1, 1, 1 };
    bool hit = false;
    for (int bounce = 0; bounce < 6; ++bounce) {
        float t;
        Mat   m;
        if (!march(o, d, bounce ? .004f : 0, t, m)) {
            if (bounce) out += weight * sky(d);
            break;
        }
        hit       = true;
        const V p = o + d * t, v = -d;
        V       n = slope(p);
        if (m == light) { out += weight * (bounce ? V{ 7, 5.6f, 3.2f } : mix(V{ 1.35f, .78f, .20f }, V{ 2.5f, 2.2f, 1.6f }, step_(.45f, .97f, simd_dot(n, v)))); break; }
        if (m == gold) n = simd_normalize(n + .05f * V{ noise(p * 26) - .5f, noise(p * 26 + 31) - .5f, noise(p * 26 + 77) - .5f });
        if (simd_dot(n, v) < .02f) n = simd_normalize(n + v * (.02f - simd_dot(n, v)));
        const float rough = m == gold ? .14f + .1f * noise(p * 5) : .06f;
        const V     h     = facet(v, n, rough * rough + .002f, g);
        const float f     = std::pow(1 - sat(simd_dot(v, h)), 5.f);
        if (m == gold) {
            const V base{ 1.f, .68f, .25f };
            weight *= base + (1 - base) * f;
            d = simd_reflect(d, h);
        } else {
            const float shine = .08f + .92f * f;
            if (g() < shine * .9f + .05f) weight *= shine / (shine * .9f + .05f), d = simd_reflect(d, h);
            else {
                weight *= (m == ruby ? V{ .62f, .004f, .014f } : V{ .001f, .045f, .62f }) * ((1 - shine) / (1 - shine * .9f - .05f));
                V a, b;
                basis(n, a, b);
                const float r = std::sqrt(g()), q = 2 * kPi * g();
                d = simd_normalize(a * (r * std::cos(q)) + b * (r * std::sin(q)) + n * std::sqrt(std::max(0.f, 1 - r * r)));
                out += weight * .06f;  // Light that comes through the stone from behind.
            }
        }
        if (simd_dot(d, n) < 0) break;
        o = p + n * .003f;
    }
    return { simd_min(out, V{ 6, 6, 6 }), hit ? 1.f : 0.f };
}

// The plate behind the grail: warm stone with the rays of the hexagon.
static V plate(float x, float y) {
    V           c   = mix(V{ .0035f, .0022f, .0014f }, V{ .030f, .017f, .008f }, step_(-1.6f, 2.1f, y)) * (.8f + .4f * fbm(V{ x * 3, y * 3, 4 }));
    const float dx  = x - kLight.x, dy = y - kLight.y, far = std::hypot(dx, dy), a = std::atan2(dx, dy);
    const auto  turn = [&](float k, float from) { return V{ std::cos(a) * k + from, std::sin(a) * k + from, 5 }; };
    const float ray  = 1.5f * std::pow(1.15f * fbm(turn(3.2f, 40), 3), 3.f) + .35f * std::pow(noise(turn(11, 90)), 3.f);
    c += V{ 1.f, .52f, .14f } * (ray * .60f * std::exp(-far / 1.0f) + .30f * std::exp(-far * 2.2f));
    c += V{ 1.f, .55f, .17f } * .035f * std::exp(-(x * x) / .9f - (y + 1.62f) * (y + 1.62f) / .02f);  // The floor below the foot.
    return c;
}

int main(int argc, char ** argv) {
    if (argc < 3) return std::fprintf(stderr, "Usage: icon PLATE.png OUT.png [SAMPLES]\n"), 2;
    const auto path = [](const char * p) { return CFURLCreateFromFileSystemRepresentation(nullptr, reinterpret_cast<const UInt8 *>(p), CFIndex(std::string(p).size()), false); };
    const auto srgb = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);

    // The alpha of the plate, and the part of it that is not shadow.
    std::vector<uint8_t> shape(size_t(kSize * kSize) * 4);
    const auto           source = CGImageSourceCreateWithURL(path(argv[1]), nullptr);
    const auto           before = source ? CGImageSourceCreateImageAtIndex(source, 0, nullptr) : nullptr;
    if (!before) return std::fprintf(stderr, "%s is not a picture\n", argv[1]), 1;
    CGContextDrawImage(CGBitmapContextCreate(shape.data(), kSize, kSize, 8, kSize * 4, srgb, uint32_t(kCGImageAlphaPremultipliedLast)), CGRectMake(0, 0, kSize, kSize), before);

    const int      grid = std::max(1, int(std::lround(std::sqrt(argc > 3 ? std::atof(argv[3]) : 16.)))), w = kSize * kFine;
    const V        view = simd_normalize(V{ 0, -kTilt, -1 });
    std::vector<V> image(size_t(w * w));
    parallel(w, [&](int j) {
        for (int i = 0; i < w; ++i) {
            Rng   g{ uint64_t(j * w + i + 1) * 0x9E3779B97F4A7C15ull };
            V     sum{};
            float alpha = 0;
            const auto at = [&](float px, float py) { return P{ (px / kFine - kSize / 2.f) / kUnit, (kSize / 2.f - py / kFine) / kUnit }; };
            for (int k = 0; k < grid * grid; ++k) {
                const P      p = at(float(i) + (float(k % grid) + g()) / float(grid), float(j) + (float(k / grid) + g()) / float(grid));
                const Sample s = trace(V{ p.x, p.y + kTilt * 3, 3 }, view, g);
                sum += s.c, alpha += s.alpha;
            }
            const P p = at(float(i) + .5f, float(j) + .5f);
            image[size_t(j * w + i)] = plate(p.x, p.y) * (1 - alpha / float(grid * grid)) + sum / float(grid * grid);
        }
    });
    std::vector<V> bright(image.size());
    for (size_t i = 0; i < image.size(); ++i) bright[i] = simd_max(image[i] - .8f, V{});
    const auto near = blur(bright, w, w, 3 * kFine), wide = blur(bright, w, w, 15 * kFine);

    std::vector<uint8_t> out(shape.size());
    const auto cover = [&](int x, int y) { return sat((float(shape[size_t((y * kSize + x) * 4 + 3)]) / 255 - .16f) / .84f); };
    for (int y = 0; y < kSize; ++y)
        for (int x = 0; x < kSize; ++x) {
            V c{};
            for (int j = 0; j < kFine; ++j)
                for (int i = 0; i < kFine; ++i) {
                    const size_t k = size_t((y * kFine + j) * w + x * kFine + i);
                    const V      s = image[k] + near[k] * .32f * V{ 1, .8f, .5f } + wide[k] * .75f * V{ 1, .58f, .2f };
                    c += V{ film(s.x), film(s.y), film(s.z) } / float(kFine * kFine);
                }
            // The edge of the plate catches some light at the top.
            float edge = 0;
            if (cover(x, y) > 0)
                for (const auto & [i, j] : { std::pair{ 0, -2 }, { -1, -2 }, { 1, -2 }, { -2, 0 }, { 2, 0 }, { 0, 2 } }) edge += (1 - cover(std::clamp(x + i, 0, kSize - 1), std::clamp(y + j, 0, kSize - 1))) * (j < 0 ? .30f : j > 0 ? .10f : .13f);
            c += V{ .85f, .52f, .20f } * std::min(edge, .9f) * (.25f + .75f * sat(1 - float(y - 50) / 300));
            const size_t k    = size_t((y * kSize + x) * 4);
            const float  part = cover(x, y);
            for (int b = 0; b < 3; ++b) out[k + size_t(b)] = uint8_t(std::lround(255 * part * std::pow(sat(c[b]), 1 / 2.2f)));
            out[k + 3] = shape[k + 3];
        }
    const auto bitmap = CGBitmapContextCreate(out.data(), kSize, kSize, 8, kSize * 4, srgb, uint32_t(kCGImageAlphaPremultipliedLast));
    const auto to     = CGImageDestinationCreateWithURL(path(argv[2]), CFSTR("public.png"), 1, nullptr);
    CGImageDestinationAddImage(to, CGBitmapContextCreateImage(bitmap), nullptr);
    return CGImageDestinationFinalize(to) ? 0 : 1;
}
