#include "theme.hpp"

#include <cmath>

namespace cex::ui {

float to_light(float v) { return v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f); }
float from_light(float v) { return v <= 0.0031308f ? v * 12.92f : 1.055f * std::pow(v, 1 / 2.4f) - 0.055f; }
Color tint(Color below, Color top, float alpha) {
    const auto add = [alpha](float a, float b) { return from_light(std::lerp(to_light(a), to_light(b), alpha)); };
    return { add(below.r, top.r), add(below.g, top.g), add(below.b, top.b), below.a };
}

// Holy: gold on the brown inside of the grail and on the dark stone around it, or on white marble. Red stays the color of a danger.
static Theme holy_theme(bool dark) {
    constexpr Color kNight = rgb(0x190f07), kRuby = rgb(0xf4697a), kRubyDay = rgb(0xb3192f);
    if (dark) {
        return {
            .dark = true, .skin = Skin::holy,
            .window = rgb(0x0b0906), .page = kNight, .divider = rgb(0x3b2712),
            .card = rgb(0x22160b), .card_rim = rgb(0x4a3319), .separator = rgb(0x382513), .row_hover = rgb(0x2f1f10),
            .text = rgb(0xfbf0da), .text2 = rgb(0xc2aa83), .text3 = rgb(0xa48b65),
            .accent = rgb(0xdfa73a), .accent_ink = rgb(0xffd982), .accent_text = rgb(0x231404),
            .sidebar_selection = rgb(0x2b1c0c), .list_selection = rgb(0x39260f),
            .well = rgb(0x120a04), .thumb = rgb(0x533a1b), .field = rgb(0x140c05),
            .switch_off = rgb(0x64503a), .knob_off = rgb(0xefe4cf), .knob = rgb(0xfffaee), .key_edge = rgb(0x0c0703),
            .button = rgb(0x2a1b0d), .button_hover = rgb(0x3e2a14), .button_press = rgb(0x1e1308), .button_on_card = rgb(0x362411),
            .picker_well = rgb(0x1a1008), .meter_off = rgb(0x574329),
            .ok = rgb(0x5fce7c), .warning = rgb(0xff9a4a), .warning_surface = rgb(0x33190a), .warning_rim = rgb(0x643616), .danger = kRuby, .danger_fill = rgb(0xb3213a),
            .removed = rgb(0xf08a92), .removed_fill = tint(kNight, kRuby, 0.13f), .added = rgb(0x9bdc9f), .added_fill = tint(kNight, rgb(0x5fce7c), 0.15f),
            .sheet_rim = rgb(0x6d4c22), .sheet_shadow = gray(0, 0.40f), .scrim = 0.78f,
            .tile_gray = rgb(0x7d7060), .tile_indigo = rgb(0x8a5ce8), .tile_blue = rgb(0x3f6be0), .tile_amber = rgb(0xe08a2b),
        };
    }
    return {
        .dark = false, .skin = Skin::holy,
        .window = rgb(0xecebe8), .page = gray(255), .divider = rgb(0xe0d6c3),
        .card = rgb(0xfcfbf8), .card_rim = rgb(0xe2d8c5), .separator = rgb(0xece5d8), .row_hover = rgb(0xf5f0e6),
        .text = rgb(0x1e1509), .text2 = rgb(0x625442), .text3 = rgb(0x6e604b),
        .accent = rgb(0xc08a1e), .accent_ink = rgb(0x825400), .accent_text = rgb(0x1e1204),
        .sidebar_selection = rgb(0xdfdace), .list_selection = rgb(0xf6ead0),
        .well = rgb(0xf0ede6), .thumb = gray(255), .field = gray(255),
        .switch_off = rgb(0xc9c3b8), .knob_off = gray(255), .knob = gray(255), .key_edge = rgb(0xd3cab9),
        .button = gray(255), .button_hover = rgb(0xf8f4ec), .button_press = rgb(0xede7da), .button_on_card = rgb(0xf5f1e8),
        .picker_well = rgb(0xf5f2ec), .meter_off = rgb(0xd6cfc2),
        .ok = rgb(0x189e3e), .warning = rgb(0xb85400), .warning_surface = rgb(0xfff0e2), .warning_rim = rgb(0xf0c8a0), .danger = kRubyDay, .danger_fill = rgb(0xb8203a),
        .removed = rgb(0xb3203a), .removed_fill = tint(kWhite, rgb(0xd0203c), 0.14f), .added = rgb(0x167c3c), .added_fill = tint(kWhite, rgb(0x16a34a), 0.13f),
        .sheet_rim = rgb(0xd8c9a8), .sheet_shadow = gray(0, 0.10f), .scrim = 0.34f,
        .tile_gray = rgb(0x7d7060), .tile_indigo = rgb(0x8a5ce8), .tile_blue = rgb(0x3f6be0), .tile_amber = rgb(0xe08a2b),
    };
}

Theme make_theme(bool dark, Skin skin) {
    if (skin == Skin::holy) return holy_theme(dark);
    const bool blood = skin == Skin::blood;
    if (dark) {
        return {
            .dark = true, .skin = skin,
            .window = gray(8), .page = gray(22), .divider = gray(40),
            .card = gray(28), .card_rim = gray(46), .separator = gray(42), .row_hover = gray(36),
            .text = gray(240), .text2 = gray(166), .text3 = gray(133),
            .accent = blood ? rgb(0xce4559) : rgb(0x4e6ef5), .accent_ink = blood ? rgb(0xff929e) : rgb(0x8eaaf8), .accent_text = gray(252),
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
        .dark = false, .skin = skin,
        .window = rgb(0xf3f3f5), .page = gray(255), .divider = rgb(0xe2e2e6),
        .card = rgb(0xfafafb), .card_rim = rgb(0xe2e2e6), .separator = rgb(0xebebee), .row_hover = rgb(0xeeeef2),
        .text = rgb(0x141416), .text2 = rgb(0x5c5c64), .text3 = rgb(0x6e6e78),
        .accent = blood ? rgb(0xba2a42) : rgb(0x3e5ce6), .accent_ink = blood ? rgb(0xa81e36) : rgb(0x304cd2), .accent_text = gray(255),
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
    return make_theme(dark, s.theme);
}

}  // namespace cex::ui
