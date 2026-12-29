#include "glyph.hpp"

#include <numbers>

namespace cex::ui {

Path grail_glyph(Point at) {
    constexpr float kTurn = 2 * std::numbers::pi_v<float>;
    const auto      p     = [at](float x, float y) { return at + Point{ 9 + x, y }; };  // From the middle of the box.
    Path            glyph;
    // The cup, from its rim to the foot and back.
    glyph.move(p(-6, 8)).line(p(6, 8)).line(p(6, 9.9f)).curve(p(6, 12.56f), p(3.3f, 13.2f), p(1, 13.7f)).line(p(1, 14.2f)).curve(p(1, 15.5f), p(4, 14.9f), p(4, 16)).line(p(4, 17));
    glyph.line(p(-4, 17)).line(p(-4, 16)).curve(p(-4, 14.9f), p(-1, 15.5f), p(-1, 14.2f)).line(p(-1, 13.7f)).curve(p(-3.3f, 13.2f), p(-6, 12.56f), p(-6, 9.9f)).close();
    // What goes the other way around is a hole.
    for (const float x : { -4.5f, -1.5f, 1.5f, 4.5f }) glyph.move(p(x + .6f, 9.5f)).arc(p(x, 9.5f), .6f, kTurn, 0, false).close();
    for (const auto [radius, step] : { std::pair(3.5f, kTurn / 6), std::pair(2.23f, -kTurn / 6) }) {
        glyph.move(p(0, 3.5f - radius));
        for (float i = 1; i < 6; ++i) glyph.line(p(radius * std::sin(i * step), 3.5f - radius * std::cos(i * step)));
        glyph.close();
    }
    return glyph;
}

}  // namespace cex::ui
