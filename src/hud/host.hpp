// The parts of macOS that the HUD uses: a window above everything, the frames of the display, the pointer, and the trackpad. Tests have their own host.
#pragma once
#include "../ui/window.hpp"
#include "indicator.hpp"
#include "renderer.hpp"

namespace cex::hud {

// The native glass behind the pill.
struct Material {
    bool  clear = true;   // Clear or frosted.
    float tint  = 0.46f;  // The strength of its dark color.
    bool  operator==(const Material &) const = default;
};
enum class Haptic : uint8_t { alignment, level_change, generic };

class Host {
  public:
    virtual ~Host() = default;
    // The host calls these. `frame` gets the time of each frame of the display while the window shows, in seconds. `buttons` gets the clicks.
    Fn<void(double)> frame;
    ui::View         buttons;
    Fn<void()>       screens_changed;

    virtual void place(ui::Rect window, float scale)                 = 0;  // Creates the window on first use.
    virtual void draw(const Indicator & pill, const Material & glass) = 0;
    virtual void show()                                              = 0;  // After the first `draw`.
    virtual void hide()                                              = 0;
    virtual void free()                                              = 0;  // Destroys the window and the memory of the graphics card.
    // The open window draws with `renderer` from now on. Each later window compiles the file `shaders`, or the file of the app if it is empty.
    virtual void use(std::unique_ptr<Renderer> renderer, std::string shaders) = 0;
    virtual void take_clicks(bool on)                                = 0;  // Without this, clicks go to the window below.
    virtual void tap(Haptic h)                                       = 0;
    virtual void announce(const std::string & text)                  = 0;  // VoiceOver says it.
    [[nodiscard]] virtual ui::Point  pointer() const                 = 0;
    [[nodiscard]] virtual ui::Screen screen_at(ui::Point p) const    = 0;
};
std::unique_ptr<Host> make_host();

}  // namespace cex::hud
