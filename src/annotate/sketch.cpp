#include "sketch.hpp"

#include <complex>

namespace cex::annotate {
namespace {

constexpr int64_t kMarkGap    = 1200;  // Milliseconds between two strokes of one mark.
constexpr size_t  kMaxStrokes = 6;

using Point = std::complex<double>;

double from_segment(Point p, Point a, Point b) {
    const Point  d       = b - a;
    const double length2 = std::norm(d), t = length2 > 0 ? std::clamp(((p - a) * std::conj(d)).real() / length2, 0.0, 1.0) : 0;
    return std::abs(p - a - t * d);
}
double cross(Point a, Point b) { return (std::conj(a) * b).imag(); }

// The measurements of a stroke. The canvas has the size 1 x 1.
struct Line {
    explicit Line(const Stroke & s) {
        for (const Dot & d : s.points) {
            const Point p(static_cast<double>(d.x) / kScale, static_cast<double>(d.y) / kScale);
            const Box   b{ p.real(), p.imag(), p.real(), p.imag() };
            box = points.empty() ? b : box.with(b);
            if (!points.empty()) length += std::abs(p - points.back());
            points.push_back(p);
        }
        if (points.empty()) return;
        gap = std::abs(points.back() - points[0]);
        for (const Point p : points) bend = std::max(bend, from_segment(p, points[0], points.back()));
    }
    [[nodiscard]] bool touches(Point p, double radius) const {
        return std::ranges::any_of(points, [&](Point q) { return std::abs(p - q) <= radius; });
    }
    std::vector<Point> points;
    Box                box;
    double             length = 0;  // Of the path.
    double             gap    = 0;  // Between the ends.
    double             bend   = 0;  // The largest distance from the straight line between the ends.
};

struct Shape {
    std::string_view name, description;
};
constexpr Shape kSketch{ "freehand", "sketch" }, kArrow{ "arrow", "arrow" }, kRect{ "rect", "boxed area" }, kCircle{ "circle", "circled area" }, kDot{ "dot", "point" };
constexpr std::pair<std::string_view, Shape> kTools[] = {
    { "arrow", kArrow }, { "rect", kRect }, { "rectangle", kRect }, { "box", kRect }, { "circle", kCircle }, { "ellipse", kCircle }, { "oval", kCircle },
    { "dot", kDot },     { "point", kDot }, { "underline", { "line", "underline" } },
};

Shape shape_of(const Stroke & s) {
    for (const auto & [tool, shape] : kTools)
        if (s.tool == tool) return shape;
    const Line   l(s);
    const size_t n = l.points.size();
    const double w = l.box.width(), h = l.box.height(), diagonal = std::hypot(w, h);
    if (n == 0) return kSketch;
    if (n == 1 || (w <= 0.025 && h <= 0.025) || (n == 2 && diagonal <= 0.03)) return kDot;

    const bool   straight = l.gap > 0.0001 && l.length <= l.gap * 1.2 + 0.004 && l.bend <= l.gap * 0.1 + 0.004;
    const bool   closed   = l.length > 0.06 && l.gap <= l.length * 0.15 && l.gap <= diagonal * 0.5;
    const double radius   = std::max(0.006, std::min(w, h) * 0.05);
    const auto   corners  = std::ranges::count_if(std::array{ Point(l.box.x0, l.box.y0), Point(l.box.x1, l.box.y0), Point(l.box.x0, l.box.y1), Point(l.box.x1, l.box.y1) },
                                                  [&](Point c) { return l.touches(c, radius); });
    if (!straight && w >= 0.02 && h >= 0.02 && corners >= (closed ? 3 : 4)) return kRect;

    const double wide = s.fw > 0 && s.fh > 0 ? w * static_cast<double>(s.fw) / static_cast<double>(s.fh) : w;  // With the proportions of the canvas.
    if (closed && w >= 0.025 && h >= 0.025 && std::max(wide, h) <= std::min(wide, h) * 2.2 && l.length >= 2 * std::min(w, h)) return kCircle;
    if (straight) return { "line", wide >= h * 2 ? "underline" : h >= wide * 2 ? "vertical line" : "diagonal line" };
    return kSketch;
}

// A straight line, and a bent shorter line at one of its ends.
bool is_arrow(const Stroke & shaft, const Stroke & head) {
    const std::string_view shape = shape_of(head).name;
    const Line             s(shaft), h(head);
    if (shape_of(shaft).name != "line" || shape == "rect" || shape == "circle" || shape == "dot" || s.gap < 0.04 || h.gap <= 0.008) return false;
    const double reach = std::max(0.06, s.gap * 0.25);
    return h.length >= h.gap * 1.25 && h.length <= s.gap * 1.1 && h.bend >= h.gap * 0.12 && (h.touches(s.points[0], reach) || h.touches(s.points.back(), reach));
}

// Two straight lines that cross near their middles.
bool is_cross(const Stroke & a, const Stroke & b) {
    const Line p(a), q(b);
    if (shape_of(a).name != "line" || shape_of(b).name != "line" || p.gap < 0.03 || q.gap < 0.03) return false;
    const Point  r = p.points.back() - p.points[0], s = q.points.back() - q.points[0], between = q.points[0] - p.points[0];
    const double area   = cross(r, s);
    const auto   middle = [](double t) { return t >= 0.12 && t <= 0.88; };
    return std::abs(area) >= 0.45 * p.gap * q.gap && middle(cross(between, s) / area) && middle(cross(between, r) / area);
}

// Makes the range from `a` to `b` at least `size` long and keeps it inside 0 ... 1.
void widen(double & a, double & b, double size) {
    if (b - a >= size) return;
    a = std::clamp((a + b - size) / 2, 0.0, 1 - size);
    b = a + size;
}

}  // namespace

// The algorithm of Ramer, Douglas, and Peucker.
void simplify(Stroke & s, double tolerance) {
    if (s.points.size() <= 2) return;
    const auto                             at = [&](size_t i) { return Point(s.points[i].x, s.points[i].y); };
    std::vector<bool>                      keep(s.points.size());
    std::vector<std::pair<size_t, size_t>> parts{ { 0, s.points.size() - 1 } };
    keep.front() = keep.back() = true;
    while (!parts.empty()) {
        const auto [first, last] = parts.back();
        parts.pop_back();
        size_t far  = first;
        double most = tolerance;
        for (size_t i = first + 1; i < last; ++i)
            if (const double d = from_segment(at(i), at(first), at(last)); d > most) far = i, most = d;
        if (far == first) continue;
        keep[far] = true;
        parts.emplace_back(first, far), parts.emplace_back(far, last);
    }
    size_t i = 0;
    std::erase_if(s.points, [&](const Dot &) { return !keep[i++]; });
}

std::vector<Mark> group_marks(std::span<const Stroke> strokes) {
    std::vector<Mark> marks;
    for (size_t i = 0; i < strokes.size(); ++i) {
        const Stroke & s = strokes[i];
        if (s.laser() || s.points.empty()) continue;
        const Box     b  = Line(s).box;
        const int64_t t0 = std::min(s.t0, s.t1), t1 = std::max(s.t0, s.t1);
        const auto    mark = std::ranges::find_last_if(marks, [&](const Mark & m) {
            constexpr double pad = 0.08;
            return m.strokes.size() < kMaxStrokes && t0 - m.t1 <= kMarkGap && m.t0 - t1 <= kMarkGap && m.box.x0 <= b.x1 + pad && b.x0 <= m.box.x1 + pad && m.box.y0 <= b.y1 + pad &&
                   b.y0 <= m.box.y1 + pad;
        });
        if (mark.empty()) {
            marks.push_back({ .id = std::format("m{}", marks.size() + 1), .strokes = { i }, .t0 = t0, .t1 = t1, .box = b });
        } else {
            Mark & m = mark.front();
            m.strokes.push_back(i);
            m.t0 = std::min(m.t0, t0), m.t1 = std::max(m.t1, t1), m.box = m.box.with(b);
        }
    }
    for (Mark & m : marks) {
        Shape shape = kSketch;
        if (m.strokes.size() == 1) shape = shape_of(strokes[m.strokes[0]]);
        if (m.strokes.size() == 2) {
            const Stroke &a = strokes[m.strokes[0]], &b = strokes[m.strokes[1]];
            if (is_arrow(a, b) || is_arrow(b, a)) shape = kArrow;
            else if (is_cross(a, b)) shape = { "cross", "crossed lines" };
        }
        m.shape = shape.name, m.description = shape.description;
    }
    return marks;
}

std::optional<Box> crop_around(std::span<const Mark> marks, std::span<const Event> events) {
    std::optional<Box> crop;
    const auto         add = [&](const Box & b) { crop = crop ? crop->with(b) : b; };
    for (const Mark & m : marks)
        if (m.box.width() >= 0 && m.box.height() >= 0) add(m.box);
    for (const Event & e : events) {
        const double x = static_cast<double>(e.x) / kScale, y = static_cast<double>(e.y) / kScale;
        if ((e.x || e.y) && x >= 0 && x <= 1 && y >= 0 && y <= 1) add({ x, y, x, y });
    }
    if (!crop) return {};
    constexpr double margin = 0.12;
    Box              c{ std::clamp(crop->x0 - margin, 0.0, 1.0), std::clamp(crop->y0 - margin, 0.0, 1.0), std::clamp(crop->x1 + margin, 0.0, 1.0), std::clamp(crop->y1 + margin, 0.0, 1.0) };
    widen(c.x0, c.x1, 0.35), widen(c.y0, c.y1, 0.28);
    return c.width() * c.height() < 0.88 ? std::optional(c) : std::nullopt;  // A crop of nearly all is not useful.
}

}  // namespace cex::annotate
