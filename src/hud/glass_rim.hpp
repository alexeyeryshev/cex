// The light on the edge of a glass island, such as the capsule of a meeting. At rest, the edge is clear glass. The red light is the one of the Live
// Words: it breathes, follows the voice, and runs around the island while the app works. `IslandLight` moves it, and `GlassRim` draws it.
//
//     IslandLight light;
//     light.launch();                              // The red light runs once around the island.
//     if (const auto wait = light.step({ .color = IslandLight::Color::red, .level = voice, .breath = 1 }, dt)) ui.frame_after(*wait);
//
//     GlassRim rim;
//     rim.prepare([&] { window.redraw(); });       // Metal starts on another thread. Until then, the edge is a plain line.
//     ui.glass(island, island_glass(22), [&] {
//         rim.draw(ui.canvas(), island, 22, light.glow());   // Below the content.
//     });
#pragma once
#include "../base/async.hpp"
#include "../ui/ui.hpp"
#include "curves.hpp"
#include "renderer.hpp"

namespace cex::hud {

class IslandLight {
  public:
    enum class Color : uint8_t { clear, red, amber };
    struct Aim {
        Color color  = Color::clear;
        float level  = 0;      // The voice now, from 0 to 1. This and the next two fields move only the red light.
        float breath = 0;      // How much the light breathes without a voice, from 0 to 1.
        bool  runs   = false;  // The light runs around the island. If not, it stays at the left end.
        bool  still  = false;  // The user wants reduced motion: the light changes only its color.
        bool  calm   = false;  // The light follows a voice with 30 frames each second, for an island that stays for hours.
    };
    // Returns the time until the next step, or nothing if the light rests.
    std::optional<std::chrono::milliseconds> step(const Aim & aim, float dt);
    void                                     launch();
    void                                     sent() { sent_ = 0; }                                    // A green light for a moment.
    void                                     ember() { red_.voice = std::max(red_.voice, 0.7f); }     // The last light of an island that goes away.
    [[nodiscard]] IslandGlow                 glow() const;

  private:
    struct Red {
        Glide strength;
        float age   = 1;                       // Seconds since the launch.
        float voice = 0, fast = 0, slow = 0;   // The voice with three speeds. `fast` is ahead of `slow` at the start of a syllable.
        float floor = 0, breath = 0;           // The light without a voice, and the seconds of its breath.
        Glide angle;                           // Of the light on its way around the island.
        float home = 0, omega = 7.6f, dock = 1;
        bool  docks = true;                    // It goes home, to the angle `home`, or it is there.
        [[nodiscard]] float onset() const { return clamp01(2.15f * (fast - 0.52f * slow)); }
    };
    [[nodiscard]] float green() const;

    Red   red_;
    Glide amber_;
    float sent_ = -1;                          // Seconds since `sent`.
};

// Clear glass with some smoke, for white text. `GlassRim` draws its edge.
ui::Glass island_glass(float radius);

class GlassRim : NoCopy {
  public:
    // The memory of the graphics card stays until `free`. `ready` runs when the light can show.
    void prepare(Fn<void()> ready);
    void free();
    [[nodiscard]] bool ready() const { return renderer_ != nullptr; }
    void               draw(ui::Canvas & canvas, Rect island, float radius, const IslandGlow & glow);

  private:
    struct Shown {
        Size       size;
        float      radius = 0, scale = 0;
        IslandGlow glow;
        bool       operator==(const Shown &) const = default;
    };
    std::unique_ptr<Renderer> renderer_;
    Sketch                    sketch_;
    Shown                     shown_;    // In the picture.
    ui::Image                 picture_;
    std::unique_ptr<Alive>    alive_;    // From `prepare` to `free`.
};

}  // namespace cex::hud
