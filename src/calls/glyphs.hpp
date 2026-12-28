// The small pictures in the capsule: the icons of its rows, and the marks of the call services.
#pragma once
#include "../ui/canvas.hpp"

namespace cex {

enum class Glyph : uint8_t { stop, pause, play, microphone, muted, terminal, copy, open, arrow, close, check };
void draw_glyph(ui::Canvas & canvas, ui::Rect box, Glyph glyph, ui::Color ink, bool bold = false);

// `name` contains the key or the label of a service, for example "meet.google.com". A page of an unknown service gets a globe,
// and an unknown app gets a camera. `paper` is the color behind the mark.
void draw_service(ui::Canvas & canvas, ui::Rect box, std::string_view name, bool page, ui::Color ink, ui::Color paper);

}  // namespace cex
