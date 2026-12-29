// The glyph of the grail, for the menu bar and for the guide: a cup with jewels, and the hexagon of light above it.
//
//     canvas.fill(ui::grail_glyph({ 10, 6 }), theme.text);
#pragma once
#include "canvas.hpp"

namespace cex::ui {

// It needs 18 × 18 points. Its edges are on whole points, so they are also sharp on a display with one pixel for each point.
Path grail_glyph(Point at = {});

}  // namespace cex::ui
