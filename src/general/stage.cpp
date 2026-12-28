#include "stage.hpp"

#include <numeric>
#include <ranges>

namespace cex {
using namespace ui;

namespace {
constexpr float kHeight = 50, kGap = 6, kScale = 0.6f;  // A key has a height of 50, and the row shows it with 30.

float half_point(float v) { return std::floor(v * 2 + 0.5f) / 2; }
}  // namespace

std::vector<StageKey> stage_keys(const Binding & b) {
    std::vector<StageKey> out;
    const auto            add = [&](Side side, std::string_view label, Mods left, Mods right) {
        if (side == Side::any) out.push_back({ std::string(label), {}, {}, left | right });
        if (side == Side::left || side == Side::both) out.push_back({ std::string(label), "Left", {}, left });
        if (side == Side::right || side == Side::both) out.push_back({ std::string(label), "Right", {}, right });
    };
    const auto cmd = [&] { add(b.cmd, "⌘", mod::left_cmd, mod::right_cmd); };
    // People say "Command Shift" for these two keys alone. In all other shortcuts, ⌘ is the last modifier.
    const bool cmd_first = b == Binding{ .shift = Side::any, .cmd = Side::any, .press = b.press };
    if (b.fn) out.push_back({ "fn", {}, "globe", mod::fn });
    add(b.ctrl, "⌃", mod::left_ctrl, mod::right_ctrl);
    add(b.opt, "⌥", mod::left_opt, mod::right_opt);
    if (cmd_first) cmd();
    add(b.shift, "⇧", mod::left_shift, mod::right_shift);
    if (!cmd_first) cmd();
    if (b.key) out.push_back({ .label = key_label(*b.key) });
    return out;
}

std::vector<Rect> stage_places(std::span<const StageKey> keys, Rect area, float right) {
    std::vector<float> widths;
    for (const StageKey & k : keys) widths.push_back(Ui::keycap_width(k.label, k.side, k.symbol));
    const float total = std::reduce(widths.begin(), widths.end()), gaps = static_cast<float>(keys.size()) - 1;
    const float scale = std::min(kScale, std::max(area.w * 0.52f - right - gaps * kGap, 24.f) / std::max(total, 1.f));
    const float gap   = std::max(kGap * scale / kScale, 2.5f), height = half_point(kHeight * scale);

    std::vector<Rect> out;
    float             x = area.right() - right - total * scale - gaps * gap;
    for (const float w : widths) {
        out.push_back({ half_point(x), half_point(area.center().y - height / 2), std::max(half_point(w * scale), 8.f), height });
        x += w * scale + gap;
    }
    return out;
}

void draw_stage(Ui & ui, Rect area, float right, const Binding & b, const HeldKeys & held) {
    const auto keys   = stage_keys(b);
    const auto places = stage_places(keys, area, right);
    for (const auto & [key, at] : std::views::zip(keys, places)) {
        const auto s    = ui.scope(key.mods);  // A new modifier can move a key, and the key stays down then.
        const auto a    = ui.area(at.inset(-10));
        const bool down = key.mods ? held.mods & key.mods : held.key && held.key == b.key;
        ui.keycap(at, key.label, ui.animate(down, 58), key.side, key.symbol);
    }
}

}  // namespace cex
