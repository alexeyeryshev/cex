// Small parts that the list, the reader, and the transcript share.
#pragma once
#include "../base/text.hpp"
#include "../ui/ui.hpp"

#include <ranges>

namespace cex {

// "18 min", "1 h 05 min".
inline std::string length_label(int64_t ms) {
    const int64_t minutes = std::max<int64_t>(ms / 60'000, 1);
    return minutes < 60 ? std::format("{} min", minutes) : std::format("{} h {:02} min", minutes / 60, minutes % 60);
}
// "Zoom · 24 min". Skips the empty parts.
inline std::string dotted(std::initializer_list<std::string_view> parts) {
    return join(parts | std::views::filter([](std::string_view s) { return !s.empty(); }), " · ");
}

// The camera in front of a meeting. It has a color in the selected row.
inline void app_tile(ui::Ui & ui, ui::Rect r, float radius, std::string_view app, bool on) {
    const ui::Theme & t    = ui.theme();
    const bool        zoom = lower(app).contains("zoom");
    ui.canvas().fill(r, !on ? t.tile_gray : zoom ? t.tile_blue : t.accent, radius);
    ui.canvas().symbol(r.centered({ r.w * 0.58f, r.w * 0.58f }), "video.fill", r.w / 2, !on ? t.page : zoom ? t.knob : t.accent_text, ui::Weight::medium);
}
// An icon with a background under the pointer.
inline bool ghost_button(ui::Ui & ui, ui::Rect r, std::string_view symbol, std::string_view tooltip, ui::Color color, ui::Here here = {}) {
    if (ui.hovers(r)) ui.canvas().fill(r, ui.theme().row_hover, ui::size::control_radius);
    return ui.icon_button(r, symbol, { .tooltip = tooltip, .color = color }, here);
}

// A text ends some way before the right edge of its area.
inline constexpr float kTextPart = 0.885f;

}  // namespace cex
