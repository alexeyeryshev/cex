// Points, sizes, and rectangles in window points. The y axis points down.
#pragma once
#include <algorithm>
#include <cmath>

namespace cex::ui {

struct Point {
    float          x = 0, y = 0;
    constexpr bool operator==(const Point &) const = default;
    constexpr Point operator+(Point o) const { return { x + o.x, y + o.y }; }
    constexpr Point operator-(Point o) const { return { x - o.x, y - o.y }; }
};
struct Size {
    float          w = 0, h = 0;
    constexpr bool operator==(const Size &) const = default;
};
struct Rect {
    float x = 0, y = 0, w = 0, h = 0;

    constexpr bool               operator==(const Rect &) const = default;
    [[nodiscard]] constexpr float right() const { return x + w; }
    [[nodiscard]] constexpr float bottom() const { return y + h; }
    [[nodiscard]] constexpr Point center() const { return { x + w / 2, y + h / 2 }; }
    [[nodiscard]] constexpr Size  size() const { return { w, h }; }
    [[nodiscard]] constexpr bool  empty() const { return w <= 0 || h <= 0; }
    [[nodiscard]] constexpr bool  contains(Point p) const { return p.x >= x && p.x < x + w && p.y >= y && p.y < y + h; }
    [[nodiscard]] constexpr bool  contains(const Rect & o) const { return o.x >= x && o.y >= y && o.right() <= right() && o.bottom() <= bottom(); }
    [[nodiscard]] constexpr bool  touches(const Rect & o) const { return x < o.right() && o.x < right() && y < o.bottom() && o.y < bottom(); }

    [[nodiscard]] constexpr Rect inset(float dx, float dy) const { return { x + dx, y + dy, std::max(w - 2 * dx, 0.f), std::max(h - 2 * dy, 0.f) }; }
    [[nodiscard]] constexpr Rect inset(float d) const { return inset(d, d); }
    [[nodiscard]] constexpr Rect moved(float dx, float dy) const { return { x + dx, y + dy, w, h }; }
    [[nodiscard]] constexpr Rect intersect(const Rect & o) const {
        const float l = std::max(x, o.x), t = std::max(y, o.y);
        return { l, t, std::max(std::min(right(), o.right()) - l, 0.f), std::max(std::min(bottom(), o.bottom()) - t, 0.f) };
    }
    [[nodiscard]] constexpr Rect unite(const Rect & o) const {
        if (empty()) return o;
        if (o.empty()) return *this;
        const float l = std::min(x, o.x), t = std::min(y, o.y);
        return { l, t, std::max(right(), o.right()) - l, std::max(bottom(), o.bottom()) - t };
    }

    // The part of this size at the center, or at the left or right edge in the vertical center.
    [[nodiscard]] constexpr Rect centered(Size s) const { return { x + (w - s.w) / 2, y + (h - s.h) / 2, s.w, s.h }; }
    [[nodiscard]] constexpr Rect at_left(Size s, float pad = 0) const { return { x + pad, y + (h - s.h) / 2, s.w, s.h }; }
    [[nodiscard]] constexpr Rect at_right(Size s, float pad = 0) const { return { right() - pad - s.w, y + (h - s.h) / 2, s.w, s.h }; }

    // Layout: cut a part off and use the rest for the next elements.
    //   Rect toolbar = body.cut_top(52);
    constexpr Rect cut_top(float d) { return d = std::min(d, h), y += d, h -= d, Rect{ x, y - d, w, d }; }
    constexpr Rect cut_bottom(float d) { return d = std::min(d, h), h -= d, Rect{ x, y + h, w, d }; }
    constexpr Rect cut_left(float d) { return d = std::min(d, w), x += d, w -= d, Rect{ x - d, y, d, h }; }
    constexpr Rect cut_right(float d) { return d = std::min(d, w), w -= d, Rect{ x + w, y, d, h }; }
};

}  // namespace cex::ui
