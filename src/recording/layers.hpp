// The layers of a recording: the clicks and the keys, in a file next to the movie (`NAME.mp4.hex-layers.json`). The movie
// does not contain them, so the editor can show or hide them. Hex and Cex use the same format.
//
//   save_layers(movie, layers);
//   if (const auto layers = load_layers(movie)) draw_layers(canvas, video, *layers, 1.5);
#pragma once
#include "../input/binding.hpp"
#include "../ui/canvas.hpp"

namespace cex::rec {

struct LayerEvent {
    enum class Kind : uint8_t { click, right_click, key };
    Kind        kind = Kind::click;
    double      time = 0;  // Seconds in the movie.
    ui::Point   at;        // Of a click, in points of the recorded area.
    std::string label;     // Of a key, for example "⌘S".
    bool        operator==(const LayerEvent &) const = default;
};
struct Layers {
    ui::Size                size;  // The recorded area in points.
    bool                    camera = false, drawing = false, clicks = false, shortcuts = false;
    std::vector<LayerEvent> events;  // In the order of time.
    bool                    operator==(const Layers &) const = default;
};

std::string           layers_path(std::string_view movie);
Result<>              save_layers(const std::string & movie, const Layers & layers);
std::optional<Layers> load_layers(const std::string & movie);  // Reads files from other apps too, so it checks everything.

// The text for a key press. Empty for a key that types text, because a movie must not show what the user writes.
std::string shortcut_label(KeyCode key, Mods mods);

// Draws the clicks and the last shortcut at this time over a video. The preview and the export both call this. The size
// depends on the size of the video only, so both look the same.
void draw_layers(ui::Canvas & canvas, ui::Rect video, const Layers & layers, double time);
// False if `draw_layers` draws nothing at this time.
bool layers_show(const Layers & layers, double time);
// When the drawing changes, in steps. A still picture needs more frames at these times.
std::vector<double> layer_times(const Layers & layers, double step);

}  // namespace cex::rec
