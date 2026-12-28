// The dictation shortcut as the keys of a keyboard.
#pragma once
#include "../input/binding.hpp"
#include "../ui/ui.hpp"

namespace cex {

struct StageKey {
    std::string      label;         // "⌥", "Space", or "fn".
    std::string_view side, symbol;  // "Left" or "Right" if only this side works, and "globe" for fn.
    Mods             mods = 0;      // Each of these modifiers presses the key. 0: the key after the modifiers.
};
std::vector<StageKey> stage_keys(const Binding & b);
// The places of the keys. The row ends `right` points before the edge of `area`, and its keys get smaller if they need more
// than half of it.
std::vector<ui::Rect> stage_places(std::span<const StageKey> keys, ui::Rect area, float right);

// What the user holds. These keys are down on the screen, too.
struct HeldKeys {
    Mods                   mods = 0;
    std::optional<KeyCode> key;
    bool                   operator==(const HeldKeys &) const = default;
};
void draw_stage(ui::Ui & ui, ui::Rect area, float right, const Binding & b, const HeldKeys & held);

}  // namespace cex
