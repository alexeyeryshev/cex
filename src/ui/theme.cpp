#include "theme.hpp"

#include <cmath>

namespace cex::ui {

float to_light(float v) { return v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f); }
float from_light(float v) { return v <= 0.0031308f ? v * 12.92f : 1.055f * std::pow(v, 1 / 2.4f) - 0.055f; }
Color tint(Color below, Color top, float alpha) {
    const auto add = [alpha](float a, float b) { return from_light(std::lerp(to_light(a), to_light(b), alpha)); };
    return { add(below.r, top.r), add(below.g, top.g), add(below.b, top.b), below.a };
}

Theme make_theme(bool dark, bool blood) {
    if (dark) {
        return {
            .dark = true, .blood = blood,
            .window = gray(8), .page = gray(22), .divider = gray(40),
            .card = gray(28), .card_rim = gray(46), .separator = gray(42), .row_hover = gray(36),
            .text = gray(240), .text2 = gray(166), .text3 = gray(133),
            .accent = blood ? rgb(0xce4559) : rgb(0x4e6ef5), .accent_ink = blood ? rgb(0xff929e) : rgb(0x8eaaf8),
            .sidebar_selection = blood ? rgb(0x271c1f) : gray(33), .list_selection = blood ? rgb(0x362227) : rgb(0x2a2a2c),
            .well = gray(17), .thumb = gray(52), .field = gray(18),
            .switch_off = gray(92), .knob_off = gray(238), .knob = gray(252), .key_edge = gray(12),
            .button = gray(30), .button_hover = gray(44), .button_press = gray(24), .button_on_card = gray(40),
            .picker_well = gray(20), .meter_off = gray(68),
            .ok = rgb(0x34d36a), .warning = rgb(0xf5a623), .warning_surface = rgb(0x282014), .warning_rim = rgb(0x4a381e), .danger = rgb(0xf87171), .danger_fill = rgb(0xc43834),
            .removed = rgb(0xec8680), .removed_fill = tint(gray(22), rgb(0xf87171), 0.13f), .added = rgb(0x88e2a4), .added_fill = tint(gray(22), rgb(0x34d36a), 0.15f),
            .sheet_rim = gray(64), .sheet_shadow = gray(0, 0.33f), .scrim = 0.78f,
            .tile_gray = rgb(0x76767c), .tile_indigo = rgb(0x8a5ce8), .tile_blue = rgb(0x4e6ef5), .tile_amber = rgb(0xf59234),
        };
    }
    return {
        .dark = false, .blood = blood,
        .window = rgb(0xf3f3f5), .page = gray(255), .divider = rgb(0xe2e2e6),
        .card = rgb(0xfafafb), .card_rim = rgb(0xe2e2e6), .separator = rgb(0xebebee), .row_hover = rgb(0xeeeef2),
        .text = rgb(0x141416), .text2 = rgb(0x5c5c64), .text3 = rgb(0x6e6e78),
        .accent = blood ? rgb(0xba2a42) : rgb(0x3e5ce6), .accent_ink = blood ? rgb(0xa81e36) : rgb(0x304cd2),
        .sidebar_selection = blood ? rgb(0xe8e0e3) : rgb(0xe5e5e9), .list_selection = blood ? rgb(0xf4e6ea) : rgb(0xeceef4),
        .well = rgb(0xeeeef1), .thumb = gray(255), .field = gray(255),
        .switch_off = rgb(0xc6c6cc), .knob_off = gray(255), .knob = gray(255), .key_edge = rgb(0xceced4),
        .button = gray(255), .button_hover = rgb(0xf4f4f7), .button_press = rgb(0xeaeaef), .button_on_card = rgb(0xf2f2f6),
        .picker_well = rgb(0xf2f2f5), .meter_off = rgb(0xd2d2d8),
        .ok = rgb(0x189e3e), .warning = rgb(0xba6c00), .warning_surface = rgb(0xfff6e6), .warning_rim = rgb(0xf0d4a8), .danger = rgb(0xcc2a24), .danger_fill = rgb(0xd6302a),
        .removed = rgb(0xc0342e), .removed_fill = tint(kWhite, rgb(0xdc2626), 0.14f), .added = rgb(0x167c3c), .added_fill = tint(kWhite, rgb(0x16a34a), 0.13f),
        .sheet_rim = rgb(0xd6d6dc), .sheet_shadow = gray(0, 0.10f), .scrim = 0.34f,
        .tile_gray = rgb(0x76767c), .tile_indigo = rgb(0x8a5ce8), .tile_blue = rgb(0x4e6ef5), .tile_amber = rgb(0xf59234),
    };
}
Theme make_theme(const Settings & s, bool system_dark) {
    const bool dark = s.appearance == Appearance::system ? system_dark : s.appearance == Appearance::dark;
    return make_theme(dark, s.theme == Skin::blood);
}

}  // namespace cex::ui
