// A HUD without a window, for the tests:
//
//     auto * host = new FakeHud;
//     Hud    hud(settings, [] { return true; }, std::unique_ptr<hud::Host>(host));
//     hud.preview(hud::Mode::listening);
//     CHECK_EQ(host->shown, 1);
#pragma once
#include "hud/hud.hpp"

namespace cex {

// Three displays next to each other.
inline const ui::Screen kLaptop{ .frame = { 0, 0, 1512, 982 }, .visible = { 0, 38, 1512, 900 }, .notch = 192, .notch_height = 32, .id = 1 };
inline const ui::Screen kLarge{ .frame = { 1512, 0, 2560, 1440 }, .visible = { 1512, 25, 2560, 1415 }, .scale = 1, .id = 42 };
inline const ui::Screen kLeft{ .frame = { -1920, 0, 1920, 1080 }, .visible = { -1920, 25, 1920, 1055 }, .scale = 1, .id = 7 };
inline ui::Screen       fake_screen_at(ui::Point p) {
    for (const auto & s : { kLaptop, kLarge, kLeft })
        if (s.frame.contains(p)) return s;
    return kLaptop;
}

struct FakeHud final : hud::Host {
    int                      drawn = 0, shown = 0, hidden = 0, freed = 0, placed = 0;
    bool                     clicks = false, words = false;
    ui::Point                at{ 100, 100 };
    ui::Rect                 window, pill;
    float                    alpha = 0;
    hud::Material            glass;
    std::vector<hud::Haptic> taps;
    std::vector<std::string> said;
    std::string              shaders;
    std::unique_ptr<hud::Renderer> renderer;

    void place(ui::Rect r, float) override { window = r, ++placed; }
    void draw(const hud::Indicator & p, const hud::Material & g) override { ++drawn, pill = p.pill(), alpha = p.alpha(), words = p.shows_words(), glass = g; }
    void show() override { ++shown; }
    void hide() override { ++hidden; }
    void free() override { ++freed; }
    void use(std::unique_ptr<hud::Renderer> r, std::string file) override { renderer = std::move(r), shaders = std::move(file); }
    void take_clicks(bool on) override { clicks = on; }
    void tap(hud::Haptic h) override { taps.push_back(h); }
    void announce(const std::string & text) override { said.push_back(text); }
    [[nodiscard]] ui::Point  pointer() const override { return at; }
    [[nodiscard]] ui::Screen screen_at(ui::Point p) const override { return fake_screen_at(p); }
};

}  // namespace cex
