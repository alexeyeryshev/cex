// The light of sparks and lightning. The lights of a frame add up like real light, so the graphics card draws them into one picture that lies over the
// page. On a light page, they are paint in the hue of the light.
//
//     Lights lights(p.c, { .gain = 1.4f });
//     lights.dot({ 100, 80 }, 4, hud::ink(c.ember), 0.5f);
//     Layer sparks = lights.start(p, painter);  // The graphics card draws while the page draws other things.
//     ...
//     sparks.draw(p);                           // In the same group of the page.
#pragma once
#include "../base/async.hpp"
#include "../hud/renderer.hpp"
#include "kit.hpp"

#include <atomic>
#include <future>

namespace cex::guide {

using hud::Ink;

// A round light. With a `softness` of 0 it is a disc.
struct Glow {
    Point at;
    float radius, softness;
    Ink   ink;
    float flat = 1;  // The height for each point of the width.
    void  light_up(Ink & surface, Point p) const;  // The surface at one point.
};
// The light of a burst on a surface: a dark one gets brighter, and a light one takes some of the hue. `k` is the strength of the light, and only a
// fifth of it is left at 0.8 of the `reach`.
std::array<Glow, 2> burst(const Look & look, Color surface, Point at, const Ink & light, float k, float reach);
// Fills a surface that the glows light up, and draws a card like that.
void lit_fill(Pen & p, Rect r, Color surface, float radius, std::span<const Glow> glows);
void lit_sheet(Pen & p, Rect r, float radius, std::span<const Glow> glows);

// A picture from the graphics card for one place of the page.
class Layer {
  public:
    void draw(Pen & p) {
        if (picture_.valid()) p.pixels(at_, picture_.get(), light_);
    }

  private:
    friend class Painter;
    Point                  at_;
    bool                   light_ = false;
    std::future<ui::Image> picture_;
};
// Lets the graphics card work on a thread of its own.
class Painter : NoCopy {
  public:
    // On a light page, a sketch starts with white paper, and the page multiplies its colors with the picture.
    static hud::Sketch sketch(const Look & look, Size size);
    // Without `light`, the picture covers a dark page. The first use makes the renderer. This takes a moment, and the layers are empty until then.
    Layer start(const Pen & p, Rect r, hud::Sketch s, bool light = true);
    void  wait() { queue_.run_and_wait([] {}); }  // For tests: after the first use, the renderer is ready then.

  private:
    std::unique_ptr<hud::Renderer> renderer_;
    bool                           used_  = false;
    std::atomic<bool>              ready_ = false;
    SerialQueue                    queue_{ "cex.guide.light", Qos::interactive };  // The last member, because its end waits for the work.
};

struct Paint {
    float gain = 1.6f, depth = 1;  // How well weak light shows on a light page. With more depth, pale gold does not get lost there.
};
class Lights {
  public:
    explicit Lights(const Look & look, const Paint & paint = {}) : look_(look), paint_(paint) {}

    void add(const Glow & g) {
        if (g.ink.a > 0) glows_.push_back(g);
    }
    void dot(Point at, float sigma, const Ink & light, float k) { add({ at, 3 * sigma, .38f, ink(light, k) }); }  // Like a point that is blurred by `sigma`.
    void disc(Point at, float radius, const Ink & light, float k) { add({ at, radius, 0, ink(light, k) }); }
    // `tail` is the part of the light that is left at the start of the line. The line is thinner there, too.
    void line(Point from, Point to, float half_width, const Ink & light, float k, float tail = 1);
    [[nodiscard]] Layer start(const Pen & p, Painter & painter) const;

  private:
    struct Line {
        Point from, to;
        float half_width;
        Ink   ink;
    };
    [[nodiscard]] Ink ink(const Ink & light, float k) const;

    const Look &      look_;
    Paint             paint_;
    std::vector<Glow> glows_;
    std::vector<Line> lines_;
};

}  // namespace cex::guide
