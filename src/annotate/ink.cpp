#include "ink.hpp"

#include <numbers>

namespace cex::annotate {
namespace {

using ui::Path, ui::Point;

constexpr float  kStart = 3, kStep = 1.2f;  // The pointer draws after it moves this far, and then in these steps.
constexpr size_t kMostDabs = 1500;

float distance(Point a, Point b) { return std::hypot(b.x - a.x, b.y - a.y); }
Point mix(Point a, Point b, float t) { return { std::lerp(a.x, b.x, t), std::lerp(a.y, b.y, t) }; }

// A point of a line, and how wide the line is there.
struct Sample {
    Point at;
    float w = 1;
};
using Line = std::vector<Sample>;
Sample mix(Sample a, Sample b, float t) { return { mix(a.at, b.at, t), std::lerp(a.w, b.w, t) }; }

// The line goes after the pen with a small delay, which removes the tremor of the hand. Its end is at the pen.
Line steady(const Line & raw) {
    Line out{ raw.front() };
    for (const Sample & s : raw)
        if (const Point p = mix(out.back().at, s.at, 0.45f); distance(p, out.back().at) >= 0.5f) out.push_back({ p, s.w });
    if (distance(raw.back().at, out.back().at) >= 0.5f) out.push_back(raw.back());
    else out.back() = raw.back();
    return out;
}
// Ink is thinner where the pen is fast.
void add_pressure(Line & line) {
    float w = line.front().w = 0.85f;
    for (size_t i = 1; i < line.size(); ++i) {
        const float speed = std::min(distance(line[i - 1].at, line[i].at) / 14, 1.f);
        line[i].w         = std::clamp(w += (1.08f - 0.36f * speed - w) * 0.32f, 0.65f, 1.12f);
    }
}
// A curve through the middle between the points, without the samples that a straight part does not need.
Line curve(const Line & p) {
    if (p.size() < 2) return p;
    Line       all;
    const auto piece = [&](Sample a, Sample control, Sample b) {
        const int steps = std::clamp(static_cast<int>(std::ceil((distance(a.at, control.at) + distance(control.at, b.at)) / 2.5f)), 2, 12);
        for (int s = 0; s < steps; ++s) {
            const float u = static_cast<float>(s) / static_cast<float>(steps);
            all.push_back(mix(mix(a, control, u), mix(control, b, u), u));
        }
    };
    Sample at = mix(p[0], p[1], 0.5f);
    piece(p[0], mix(p[0], at, 0.5f), at);
    for (size_t i = 1; i + 1 < p.size(); ++i) {
        const Sample to = mix(p[i], p[i + 1], 0.5f);
        piece(at, p[i], to);
        at = to;
    }
    piece(at, mix(at, p.back(), 0.5f), p.back());

    Line out{ all.front() };
    for (size_t i = 1; i < all.size(); ++i) {
        const Sample a = out.back(), b = all[i], c = i + 1 < all.size() ? all[i + 1] : p.back();
        const Point  u = b.at - a.at, v = c.at - b.at;
        const float  run = std::hypot(u.x, u.y);
        if (u.x * v.x + u.y * v.y < 0.99995f * run * std::hypot(v.x, v.y) || run > 12 || std::abs(b.w - a.w) > 0.02f) out.push_back(b);
    }
    out.push_back(p.back());
    return out;
}

// The area of a line. Its pieces have a common edge, and discs round off the ends and the sharp turns. All parts turn in
// the same direction: two that do not would cancel out where the line crosses itself.
Path outline(const Line & line, const auto & radius) {
    Path  out;
    Point before, a, b;  // The direction of the last piece, and its corners.
    for (size_t i = 0; i < line.size(); ++i) {
        const bool  last = i + 1 == line.size();
        const Point at   = line[i].at;
        const float r    = radius(std::clamp(line[i].w, 0.f, 1.2f)), length = last ? 0 : distance(at, line[i + 1].at);
        const Point to   = length > 1e-4f ? Point{ (line[i + 1].at.x - at.x) / length, (line[i + 1].at.y - at.y) / length } : before;
        const Point across{ -(to.y + before.y), to.x + before.x };
        const float width = std::hypot(across.x, across.y), k = width > 1e-4f ? r / width : 0;
        const Point c{ at.x + across.x * k, at.y + across.y * k }, d{ at.x - across.x * k, at.y - across.y * k };
        if (i > 0) {
            const bool back = (d.x - a.x) * (b.y - c.y) - (d.y - a.y) * (b.x - c.x) < 0;
            out.move(a).line(back ? b : c).line(d).line(back ? c : b).close();
        }
        if (r > 0.01f && (i == 0 || last || to.x * before.x + to.y * before.y < 0.9f)) out.move({ at.x + r, at.y }).arc(at, r, 0, 2 * std::numbers::pi_v<float>).close();
        before = to, a = c, b = d;
    }
    return out;
}

float smooth(float t) { return t = std::clamp(t, 0.f, 1.f), t * t * (3 - 2 * t); }

// The beam of the laser pointer, from back to front: a soft glow, a ruby body, and a white core. The glow is some weak
// shapes, one inside the other, because a blur would work on all of the screen that the tail crosses.
void add_beam(std::vector<Shape> & out, Line tail) {
    Line line = curve(steady(tail));
    // The tail becomes thin at its end, and with its age.
    float length = 0, done = 0;
    for (size_t i = 1; i < line.size(); ++i) length += distance(line[i - 1].at, line[i].at);
    for (size_t i = 0; i < line.size(); ++i) {
        if (i > 0) done += distance(line[i - 1].at, line[i].at);
        const float u = std::min(done / std::clamp(length, 16.f, 140.f), 1.f);
        line[i].w     = u * (2 - u) * smooth(line[i].w);
    }
    constexpr int kGlow = 8;
    float         lit   = 0;
    for (int i = 0; i < kGlow; ++i) {
        const float light = 0.5f * smooth(static_cast<float>(i + 1) / kGlow), reach = 12 - 1.2f * static_cast<float>(i);
        out.push_back({ outline(line, [reach](float w) { return reach * (0.28f + 0.72f * w) * std::min(1.f, w * 12); }), ui::fade(kLaserColor, (light - lit) / (1 - lit)) });
        lit = light;
    }
    out.push_back({ outline(line, [](float w) { return 2.45f * std::pow(w, 0.68f); }), ui::fade(kLaserColor, 0.88f) });
    out.push_back({ outline(line, [](float w) { return 0.9f * std::pow(w, 0.82f); }), ui::rgb(0xfff7f7, 0.95f) });
}

}  // namespace

// --- What the user does -------------------------------------------------------------------------------------------

Pen::Mode Pen::mode() const {
    const bool held = hold_ || (mods_ & mod::shift && !types_), laser = mods_ & mod::opt && !hold_ && (lock_ || held);
    return { .locked = lock_, .held = held, .laser = down_ ? traces_.back().laser : laser, .draws = down_ };
}
bool Pen::handle(const ui::Event & e, int64_t now) {
    using Kind = ui::Event::Kind;
    modifiers(e.mods, now);
    switch (e.kind) {
        case Kind::key:
            if (e.key != key::escape) key(now);
            else if (lock_) return lock(false, now), true;
            break;
        case Kind::down: press(e.at, now); break;
        case Kind::up: release(e.at, now); break;
        default: move(e.at, now);
    }
    return false;
}
void Pen::update(int64_t now) {
    if (!(mods_ & mod::shift)) types_ = false;
    else if (mods_ & (mod::cmd | mod::ctrl)) types_ = true;
    const bool free = !lock_ && (hold_ || (mods_ & mod::shift && !types_)), laser = free && mods_ & mod::opt && !hold_;
    if (free == free_ && laser == laser_) return;
    if (free_) lift(now);
    free_ = free, laser_ = laser, anchor_.reset();
    if (free) move(at_, now);
}
void Pen::modifiers(Mods held, int64_t now) { mods_ = held, update(now); }
void Pen::key(int64_t now) {
    if (mods_ & mod::shift && !down_) types_ = true, update(now);
}
void Pen::hold(bool on, int64_t now) {
    if (on != hold_) hold_ = on, types_ = true, update(now);
}
void Pen::lock(bool on, int64_t now) {
    if (on == lock_) return;
    lift(now);
    lock_ = on, update(now);
}
void Pen::move(Point at, int64_t now) {
    at_ = at;
    if (!inside(at)) return lift(now), anchor_.reset();
    if (down_) return add(at, now);
    if (!free_) return;
    if (!anchor_) anchor_ = at;
    else if (distance(*anchor_, at) >= kStart) begin(*anchor_, laser_, now), add(at, now);
}
void Pen::press(Point at, int64_t now) {
    at_ = at;
    if (!inside(at)) return;
    if (lock_) lift(now), begin(at, mods_ & mod::opt, now);
    else if (!free_) clicks_.push_back({ .t = now, .kind = "click", .x = std::lround(at.x / size_.w * kScale), .y = std::lround(at.y / size_.h * kScale) });
}
void Pen::release(Point at, int64_t now) {
    if (!lock_) return;
    move(at, now);
    lift(now);
}
void Pen::begin(Point at, bool laser, int64_t now) {
    traces_.push_back({ .laser = laser, .dabs = { { at, now } }, .end = now });
    down_ = true;
}
void Pen::add(Point at, int64_t now) {
    Trace & t = traces_.back();
    t.end     = now;
    if (distance(t.dabs.back().at, at) < kStep) return;
    if (t.dabs.size() >= kMostDabs) {  // A very long line keeps each second point.
        for (size_t i = 0; 2 * i < t.dabs.size(); ++i) t.dabs[i] = t.dabs[2 * i];
        t.dabs.resize((t.dabs.size() + 1) / 2);
    }
    t.dabs.push_back({ at, now });
}
void Pen::lift(int64_t now) {
    if (!std::exchange(down_, false)) return;
    Trace & t = traces_.back();
    t.end     = now;
    Stroke s{ .t0 = t.dabs.front().t, .t1 = now, .fw = std::lround(size_.w), .fh = std::lround(size_.h),
              .color = t.laser ? "#FF2930" : "#FF3B30", .width = kInkWidth, .tool = t.laser ? "laser" : "freehand" };
    for (const Dab & d : t.dabs) s.points.push_back({ static_cast<int32_t>(std::lround(d.at.x / size_.w * kScale)), static_cast<int32_t>(std::lround(d.at.y / size_.h * kScale)), d.t - s.t0 });
    strokes_.push_back(std::move(s));
}
void Pen::clear() { down_ = false, traces_.clear(), strokes_.clear(), clicks_.clear(); }

// --- What the user sees -------------------------------------------------------------------------------------------

std::vector<Shape> Pen::shapes(int64_t now) {
    const Trace * const active = down_ ? &traces_.back() : nullptr;
    std::vector<Shape>  out;
    for (Trace & t : traces_) {
        if (t.laser) {
            Line tail;
            for (size_t i = 0; i < t.dabs.size(); ++i) {
                const Dab & d    = t.dabs[i];
                const Dab * next = i + 1 < t.dabs.size() ? &d + 1 : nullptr;
                if (const float life = 1 - static_cast<float>(now - d.t) / kLaserTime; life >= 0) tail.push_back({ d.at, life });
                // The tail starts between two points, so that it does not jump.
                else if (next && now - next->t < kLaserTime)
                    tail.push_back({ mix(d.at, next->at, static_cast<float>(now - kLaserTime - d.t) / static_cast<float>(next->t - d.t)), 0 });
            }
            if (tail.size() > 1) add_beam(out, std::move(tail));
            continue;
        }
        std::optional<Path> path = t.whole;
        if (!path) {
            Line line;
            for (const Dab & d : t.dabs) line.push_back({ d.at });
            line = steady(line);
            add_pressure(line);
            path = outline(curve(line), [](float w) { return kInkWidth / 2 * w; });
            if (&t != active) t.whole = path;
        }
        const float age = &t == active ? 0 : std::max(0.f, static_cast<float>(now - t.end - life_.stay) / static_cast<float>(life_.fade));
        if (age < 1) out.push_back({ *path, ui::fade(kPenColor, (1 - age) * (1 - age)) });
    }
    if (free_ && inside(at_)) out.push_back({ std::move(Path().ellipse({ at_.x - 2, at_.y - 2, 4, 4 })), kPenColor });
    std::erase_if(traces_, [&](const Trace & t) { return !(down_ && &t == &traces_.back()) && now - t.end >= (t.laser ? kLaserTime : life_.stay + life_.fade); });
    return out;
}

}  // namespace cex::annotate
