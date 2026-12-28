#include "bitmap.hpp"

#include <CoreGraphics/CoreGraphics.h>
#include <cmath>

namespace cex {

Bitmap Bitmap::draw(int w, int h, const Fn<void(ui::Canvas &)> & f) {
    Bitmap b{ std::max(w, 1), std::max(h, 1), {} };
    b.pixels.resize(static_cast<size_t>(b.w) * static_cast<size_t>(b.h));
    const std::unique_ptr<CGColorSpace, decltype(&CGColorSpaceRelease)> space(CGColorSpaceCreateWithName(kCGColorSpaceSRGB), CGColorSpaceRelease);
    const std::unique_ptr<CGContext, decltype(&CGContextRelease)>       context(
        CGBitmapContextCreate(b.pixels.data(), static_cast<size_t>(b.w), static_cast<size_t>(b.h), 8, static_cast<size_t>(b.w) * 4, space.get(), uint32_t{ kCGImageAlphaPremultipliedLast }),
        CGContextRelease);
    if (!context) return b;
    CGContextSetAllowsFontSmoothing(context.get(), false);
    CGContextTranslateCTM(context.get(), 0, b.h);
    CGContextScaleCTM(context.get(), 1, -1);
    ui::Canvas canvas(context.get(), { 0, 0, static_cast<float>(b.w), static_cast<float>(b.h) }, 1);
    f(canvas);
    return b;
}

namespace {

// Three averages of `2r + 1` rows. A sum for each column moves down, so the cost does not depend on `r`.
void average_rows(std::vector<uint32_t> & px, int w, int h, int r, std::optional<uint32_t> above, std::optional<uint32_t> below) {
    const auto                  n = static_cast<size_t>(w);
    const std::vector<uint32_t> top(n, above.value_or(0)), bottom(n, below.value_or(0));
    std::vector<uint32_t>       out(px.size()), sum(n * 4);
    const float                 k = 1.f / static_cast<float>(2 * r + 1);
    for (int pass = 0; pass < 3; ++pass) {
        const auto row = [&](int y) {
            const auto             inside = [&](int i) { return px.data() + n * static_cast<size_t>(i); };
            const uint32_t * const p      = y < 0 ? (above ? top.data() : inside(0)) : y >= h ? (below ? bottom.data() : inside(h - 1)) : inside(y);
            return reinterpret_cast<const uint8_t *>(p);
        };
        std::ranges::fill(sum, 0);
        for (int y = -r; y <= r; ++y) {
            const uint8_t * p = row(y);
            for (uint32_t & s : sum) s += *p++;
        }
        for (int y = 0; y < h; ++y) {
            const uint8_t * const next = row(y + r + 1), * const last = row(y - r);
            uint8_t * const       to   = reinterpret_cast<uint8_t *>(out.data() + n * static_cast<size_t>(y));
            for (size_t i = 0; i < n * 4; ++i) {
                to[i] = static_cast<uint8_t>(static_cast<float>(sum[i]) * k + 0.5f);
                sum[i] += static_cast<uint32_t>(next[i]) - last[i];
            }
        }
        px.swap(out);
    }
}
void transpose(std::vector<uint32_t> & px, int w, int h) {
    constexpr size_t      kTile   = 32;  // Small squares stay in the cache.
    const auto            columns = static_cast<size_t>(w), rows = static_cast<size_t>(h);
    std::vector<uint32_t> out(px.size());
    for (size_t y0 = 0; y0 < rows; y0 += kTile)
        for (size_t x0 = 0; x0 < columns; x0 += kTile)
            for (size_t y = y0; y < std::min(y0 + kTile, rows); ++y)
                for (size_t x = x0; x < std::min(x0 + kTile, columns); ++x) out[x * rows + y] = px[y * columns + x];
    px.swap(out);
}

}  // namespace

void blur(Bitmap & b, float sigma, const Outside & o) {
    if (b.pixels.empty() || sigma <= 0) return;
    const int r = std::max(1, static_cast<int>(std::lround(std::sqrt(sigma * sigma + 0.25f) - 0.5f)));  // Three averages of this size have the same variance.
    average_rows(b.pixels, b.w, b.h, r, o.top, o.bottom);
    transpose(b.pixels, b.w, b.h);
    average_rows(b.pixels, b.h, b.w, r, o.left, o.right);
    transpose(b.pixels, b.h, b.w);
}

void pixelate(Bitmap & b, float block) {
    struct Sum {
        uint32_t c[4] = {}, n = 0;
    };
    const auto       w = static_cast<size_t>(b.w), h = static_cast<size_t>(b.h);
    const auto       cells = [block](size_t length) { return static_cast<size_t>(std::max(std::ceil(static_cast<float>(length) / block), 1.f)); };
    const size_t     columns = cells(w), rows = cells(h);
    std::vector<Sum> sums(columns);
    // One row of cells after the other.
    for (size_t row = 0; row < rows; ++row) {
        const size_t from = row * h / rows, to = (row + 1) * h / rows;
        std::ranges::fill(sums, Sum{});
        for (const bool write : { false, true })
            for (size_t y = from; y < to; ++y)
                for (size_t x = 0; x < w; ++x) {
                    Sum &      s = sums[x * columns / w];
                    uint32_t & p = b.pixels[y * w + x];
                    if (!write) ++s.n;
                    uint32_t mean = 0;
                    for (int i = 0; i < 4; ++i) write ? mean |= (s.c[i] + s.n / 2) / s.n << (8 * i) : s.c[i] += p >> (8 * i) & 0xff;
                    if (write) p = mean;
                }
    }
}

void fake_text(Bitmap & b, float sigma, float scale) {
    constexpr uint32_t kPaper = rgba(0xc7cbd1), kInk = rgba(0x67727f);
    std::ranges::fill(b.pixels, kPaper);
    // Bars of different sizes, as if someone wrote there.
    for (int i = 0; static_cast<float>(i) * scale < static_cast<float>(b.w); i += 12) {
        const float top = 0.25f * static_cast<float>(b.h), height = static_cast<float>(b.h) * (0.35f + 0.2f * std::sin(static_cast<float>(i)));
        const int   x0 = static_cast<int>(std::lround(static_cast<float>(i) * scale)), x1 = std::min(static_cast<int>(std::lround(static_cast<float>(i + 5 + i % 7) * scale)), b.w);
        for (int y = static_cast<int>(std::lround(top)); y < std::min(static_cast<int>(std::lround(top + height)), b.h); ++y)
            std::fill_n(b.pixels.begin() + static_cast<ptrdiff_t>(y) * b.w + x0, std::max(x1 - x0, 0), kInk);
    }
    blur(b, sigma, { kPaper, kPaper, kPaper, kPaper });
}

}  // namespace cex
