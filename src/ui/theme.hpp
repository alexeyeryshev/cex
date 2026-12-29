// Colors and sizes of the windows.
#pragma once
#include "../store/settings.hpp"

#include <algorithm>

namespace cex::ui {

struct Color {
    float          r = 0, g = 0, b = 0, a = 1;  // sRGB.
    constexpr bool operator==(const Color &) const = default;
};
constexpr Color rgb(uint32_t hex, float alpha = 1) {
    return { static_cast<float>(hex >> 16 & 255) / 255, static_cast<float>(hex >> 8 & 255) / 255, static_cast<float>(hex & 255) / 255, alpha };
}
constexpr Color gray(int level, float alpha = 1) { return rgb(static_cast<uint32_t>(level) * 0x010101u, alpha); }
constexpr Color fade(Color c, float alpha) { return { c.r, c.g, c.b, c.a * alpha }; }
constexpr Color mix(Color a, Color b, float t) {
    t = std::clamp(t, 0.f, 1.f);
    return { std::lerp(a.r, b.r, t), std::lerp(a.g, b.g, t), std::lerp(a.b, b.b, t), std::lerp(a.a, b.a, t) };
}
inline constexpr Color kClear{ 0, 0, 0, 0 }, kWhite = gray(255), kBlack = gray(0);

// Two lights add up, but their sRGB numbers do not. So a thin layer looks brighter with light than with the numbers.
float to_light(float srgb);
float from_light(float light);
Color tint(Color below, Color top, float alpha);  // A layer of `top` on `below`, with light.

struct Theme {
    bool  dark = true;
    Skin  skin = Skin::standard;
    Color window, page, divider;                  // The background and the sidebar; the page on it; the page edge.
    Color card, card_rim, separator, row_hover;   // Grouped rows.
    Color text, text2, text3;                     // Main text, descriptions, quiet hints.
    Color accent, accent_ink, accent_text;        // Of a control that is on, of text and symbols, and of text on `accent`.
    Color sidebar_selection, list_selection;
    Color well, thumb, field;                     // Segmented controls and text fields.
    Color switch_off, knob_off, knob, key_edge;
    Color button, button_hover, button_press, button_on_card;
    Color picker_well, meter_off;
    Color ok, warning, warning_surface, warning_rim, danger, danger_fill;
    Color removed, removed_fill, added, added_fill;  // Differences in the history.
    Color sheet_rim, sheet_shadow;
    float scrim = 0;  // The part of the light that a sheet takes from the window.
    Color tile_gray, tile_indigo, tile_blue, tile_amber;

    // The accent as small text and as a symbol on a card. Gold is too light for them on white.
    [[nodiscard]] constexpr Color link() const { return skin == Skin::holy && !dark ? accent_ink : accent; }
};
Theme make_theme(bool dark, Skin skin = Skin::standard);
// The titles of the Holy theme go from the first color down to the second.
constexpr std::pair<Color, Color> title_gold(bool dark) { return dark ? std::pair{ rgb(0xfff4d2), rgb(0xe2aa42) } : std::pair{ rgb(0xb67a12), rgb(0x6f4600) }; }
Theme make_theme(const Settings & s, bool system_dark);

// Sizes in points.
namespace size {
inline constexpr float window_w = 880, window_h = 660, sidebar = 196, body_inset = 8, header = 52, page_pad = 20, max_column = 680;
inline constexpr float row = 42, detail_row = 50, tall_row = 54, picker_row = 32, row_pad = 16, row_icon = 24, section_gap = 38;
inline constexpr float body_radius = 12, card_radius = 10, control_radius = 6, badge_radius = 6, sheet_radius = 14;
inline constexpr float control_h = 24, switch_w = 36, switch_h = 18, dot = 6, icon_hit = 24, segment_pad = 11;
inline constexpr float title = 17, headline = 15, body = 13, control = 12.5f, sub = 12, caption = 11.5f, micro = 11;  // Text.
}  // namespace size

}  // namespace cex::ui
