// Parts of the path tracers in this folder: noise, distances to shapes, rough mirrors, and the finish of a picture.
#pragma once
#include <algorithm>
#include <atomic>
#include <cmath>
#include <numbers>
#include <simd/simd.h>
#include <span>
#include <thread>
#include <vector>

using V = simd_float3;
using P = simd_float2;
constexpr float kPi = std::numbers::pi_v<float>;

inline float mix(float a, float b, float t) { return a + (b - a) * t; }
inline V     mix(V a, V b, float t) { return a + (b - a) * t; }
inline float sat(float x) { return std::clamp(x, 0.f, 1.f); }
inline float step_(float a, float b, float x) { const float t = sat((x - a) / (b - a)); return t * t * (3 - 2 * t); }
inline float smin(float a, float b, float k) { const float h = std::max(k - std::fabs(a - b), 0.f) / k; return std::min(a, b) - h * h * k * .25f; }
inline float bell(float x) { return std::exp(-x * x); }

// --- Noise ---
inline float hash(int x, int y, int z) {
    uint32_t n = uint32_t(x) * 374761393u + uint32_t(y) * 668265263u + uint32_t(z) * 2147483647u;
    n = (n ^ (n >> 13)) * 1274126177u;
    return float((n ^ (n >> 16)) & 0xffffff) / float(0xffffff);
}
inline float noise(V p) {
    const V f{ std::floor(p.x), std::floor(p.y), std::floor(p.z) }, t = p - f, u = t * t * (3 - 2 * t);
    const int x = int(f.x), y = int(f.y), z = int(f.z);
    const auto edge = [&](int j, int k) { return mix(hash(x, y + j, z + k), hash(x + 1, y + j, z + k), u.x); };
    return mix(mix(edge(0, 0), edge(1, 0), u.y), mix(edge(0, 1), edge(1, 1), u.y), u.z);
}
inline float fbm(V p, int n = 5) {
    float sum = 0, a = .5f;
    for (int i = 0; i < n; ++i, a *= .5f, p = p * 2.03f + V{ 7.1f, 3.7f, 1.3f }) sum += a * noise(p);
    return sum;
}

// --- Distances ---
inline float segment(P p, P a, P b) {
    const P v = b - a;
    return simd_length(p - a - v * sat(simd_dot(p - a, v) / std::max(simd_dot(v, v), 1e-9f)));
}
inline float polygon(P p, std::span<const P> q) {
    float d = 1e9f, s = 1;
    for (size_t i = 0, j = q.size() - 1; i < q.size(); j = i++) {
        d = std::min(d, segment(p, q[i], q[j]));
        if ((q[i].y > p.y) != (q[j].y > p.y) && p.x < (q[j].x - q[i].x) * (p.y - q[i].y) / (q[j].y - q[i].y) + q[i].x) s = -s;
    }
    return s * d;
}
inline float fold(float a, float n) { const float s = 2 * kPi / n; return a - s * std::round(a / s); }
inline float hexagon(float x, float y, float r) {  // Points up.
    x = std::fabs(x), y = std::fabs(y);
    return std::max(x, x * .5f + y * .8660254f) - r;
}

// --- Light ---
struct Rng {
    uint64_t s;
    float operator()() { s ^= s << 13, s ^= s >> 7, s ^= s << 17; return float(s >> 40) * (1.f / 16777216); }
};
inline void basis(V n, V & a, V & b) {
    a = simd_normalize(std::fabs(n.x) > .9f ? simd_cross(n, V{ 0, 1, 0 }) : simd_cross(n, V{ 1, 0, 0 })), b = simd_cross(n, a);
}
inline V facet(V v, V n, float rough, Rng & g) {  // The half vector of a rough mirror (GGX, visible normals).
    V a, b;
    basis(n, a, b);
    const V     e = simd_normalize(V{ rough * simd_dot(v, a), rough * simd_dot(v, b), simd_dot(v, n) });
    const float l = e.x * e.x + e.y * e.y;
    const V     t = l > 0 ? V{ -e.y, e.x, 0 } / std::sqrt(l) : V{ 1, 0, 0 }, u = simd_cross(e, t);
    const float r = std::sqrt(g()), f = 2 * kPi * g(), x = r * std::cos(f), s = .5f * (1 + e.z), y = mix(std::sqrt(std::max(0.f, 1 - x * x)), r * std::sin(f), s);
    const V     h = t * x + u * y + e * std::sqrt(std::max(0.f, 1 - x * x - y * y));
    return simd_normalize(a * (rough * h.x) + b * (rough * h.y) + n * std::max(1e-4f, h.z));
}

// --- The picture ---
template <class F> void parallel(int n, F f) {
    std::atomic<int>          next = 0;
    std::vector<std::jthread> all;
    for (unsigned i = 0; i < std::max(2u, std::thread::hardware_concurrency() / 2); ++i)
        all.emplace_back([&] { for (int k; (k = next++) < n;) f(k); });
}
inline std::vector<V> blur(std::vector<V> in, int w, int h, int r) {
    std::vector<V> out(in.size());
    for (int pass = 0; pass < 3; ++pass) {
        for (const bool down : { false, true }) {
            const int lines = down ? w : h, n = down ? h : w;
            parallel(lines, [&](int l) {
                const auto at = [&](int i) { i = std::clamp(i, 0, n - 1); return down ? size_t(i * w + l) : size_t(l * w + i); };
                V sum{};
                for (int i = -r; i <= r; ++i) sum += in[at(i)];
                for (int i = 0; i < n; ++i) out[at(i)] = sum / float(2 * r + 1), sum += in[at(i + r + 1)] - in[at(i - r)];
            });
            std::swap(in, out);
        }
    }
    return in;
}
inline float film(float x) { x *= .92f; return sat(x * (2.51f * x + .03f) / (x * (2.43f * x + .59f) + .14f)); }
