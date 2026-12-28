// The effects of the guide: words that fly from the voice pill into a text field, confetti, and fireworks. Each is a function of the time since
// it started.
#pragma once
#include "light.hpp"

#include <optional>

namespace cex::guide {

// A word on its way from the voice pill to its place in a field.
struct Flight {
    // `force` is 0 for a word that drifts over and 1 for a word that slams in. The word lands `land` points tall. The words fly around both sides.
    Flight(Point pill, Point to, float start, float force, float land, size_t index);

    Point from, to;
    float start, force, land;
    float size, bend, seconds, overshoot;

    struct Moment {
        Point at, speed;
        float size, tilt = 0, heat, alpha = 1;
    };
    struct Rest {
        float alpha, heat;
    };
    [[nodiscard]] float                 lands() const { return start + seconds; }
    [[nodiscard]] std::optional<Moment> in_air(float now) const;
    // The word in the field, still warm. With `still` it appears there and does not fly.
    [[nodiscard]] std::optional<Rest>   at_rest(float now, bool still) const;
    // How far the landing throws something, `t` seconds after it, and the swing of it.
    [[nodiscard]] Point                 kick(float t, float push, float hertz, float damping) const;
    [[nodiscard]] Point                 heading() const;  // The direction of the word when it lands.

  private:
    [[nodiscard]] Point point(float age) const;
};

// The light that a hot word gives off, `blur` points wide, on a surface.
void draw_glow(Pen & p, std::string_view word, const Type & type, Point at, float size, float tilt, float blur, Color ink, float light, Color on);
void draw_flying(Pen & p, std::string_view word, const Type & type, const Flight::Moment & m);
void draw_landed(Pen & p, std::string_view word, const Type & type, Point middle, const Flight::Rest & rest, float now, size_t index);
void draw_impact(Pen & p, const Flight & f, size_t index, float now);  // A ring and sparks where a word hit.
// The caret of a text field. `at` is the top left of its line.
void draw_caret(Pen & p, Point at, float line);

inline constexpr float kConfettiSeconds = 2.4f, kFireworksSeconds = 3.4f;
void draw_confetti(Pen & p, Rect stage, float t);  // Paper from both sides.
// The fireworks around a card on the stage of the demo, which is 500 points wide. The bursts light the page and the card.
class Fireworks {
  public:
    // `t` is the time since the start. With `still`, only a soft light comes and goes.
    Fireworks(Rect card, float t, bool still);
    [[nodiscard]] std::vector<Glow> on(const Look & look, Color surface) const;  // The light of the bursts on a surface.
    [[nodiscard]] Layer start(const Pen & p, Painter & painter) const;           // The sparks, and the light on the page.

  private:
    struct Flash {
        Point    at;
        Ink      light;
        float    strength, reach;
    };
    float              t_;
    bool               sparks_;
    std::vector<Flash> flashes_;
};

}  // namespace cex::guide
