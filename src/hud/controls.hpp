// The two buttons in the ends of the pill. The pill opens for them while the pointer is over it: cancel at the left, and at the right "lock", which
// continues the recording without the key, or "finish".
#pragma once
#include "curves.hpp"
#include "sketch.hpp"

namespace cex::hud {

class Controls {
  public:
    enum class Recording : uint8_t { none, held, toggled, hands_free };  // No buttons; with the key down; between two presses of the key; locked.
    enum class Button : uint8_t { none, cancel, lock, finish };
    static constexpr float kWing = 34;  // The width of an open button.

    // `pill` is the pill without buttons. With `words`, an open button stays under the pointer while the pill grows.
    void step(float dt, Rect pill, bool words, Recording recording, Point pointer);
    void reset() { *this = {}; }
    // The user locked the recording. For a moment, a second click does nothing.
    void lock();

    [[nodiscard]] Rect   pill() const { return pill_; }  // With the buttons.
    [[nodiscard]] Rect   lane(Rect pill) const;          // The part for the words.
    [[nodiscard]] float  wing() const { return clamp01(open_.value) * std::clamp(pill_.h, 26.f, kWing); }
    [[nodiscard]] bool   open() const { return open_.value > 0; }
    [[nodiscard]] bool   ready() const { return guard_ <= 0; }
    [[nodiscard]] Button right() const { return locked_ ? Button::finish : Button::lock; }
    [[nodiscard]] Rect   area(Button b) const;           // Where the pointer presses it. Empty while the pill is closed.
    [[nodiscard]] Button at(Point p) const;
    [[nodiscard]] ButtonGlow glow() const;
    void draw(Sketch & s) const;

  private:
    Rect  pill_;
    Glide open_, cancel_, right_, tilt_;  // The pill opens, a button has the pointer, and the light follows the pointer.
    Glide left_inset_, right_inset_;      // Space that the words leave to a button.
    bool  locked_ = false;
    float grace_ = 0, guard_ = 0;         // Seconds: the pill stays open, and a click does nothing.
};

}  // namespace cex::hud
