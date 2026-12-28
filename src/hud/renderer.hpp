// Draws a `Sketch` with Metal, into a window or into a picture.
//
//   auto renderer = Renderer::make();   // On any thread. The first time after an update of the app, macOS compiles the shaders.
//   ui::Image image = (*renderer)->picture(sketch, { 120, 80 }, 2);
//
// The memory of the graphics card goes away with the renderer.
#pragma once
#include "../base/core.hpp"
#include "sketch.hpp"

#ifdef __OBJC__
@class CAMetalLayer;
#endif

namespace cex::hud {

class Renderer : NoCopy {
  public:
    // `path` is a file with other shaders. Without it, the renderer has the shaders of the app. The error has the text of the compiler.
    static Result<std::unique_ptr<Renderer>> make(const std::string & path = {});
    ~Renderer();

    ui::Image picture(const Sketch & sketch, Size size, float scale);
#ifdef __OBJC__
    // `together` shows the frame at the same time as the changes of the views in this pass of the run loop.
    void draw(const Sketch & sketch, CAMetalLayer * layer, float scale, bool together);
#endif

  private:
    struct Impl;
    explicit Renderer(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

}  // namespace cex::hud
