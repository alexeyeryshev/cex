#include "shortcuts.hpp"

namespace cex {
namespace {

struct Row {
    std::string_view                  name;
    std::optional<Binding> Settings::* keys = nullptr;
};
// In the order of `Slot`.
constexpr Row kRows[] = {
    { "Primary shortcut" },
    { "Paste last", &Settings::paste_last_hotkey },
    { "Cancel dictation" },
    { "Capture area", &Settings::capture_area_hotkey },
    { "Capture window", &Settings::capture_window_hotkey },
    { "Capture screen", &Settings::capture_screen_hotkey },
    { "Capture OCR", &Settings::capture_text_hotkey },
    { "Capture recording", &Settings::capture_record_hotkey },
    { "Annotate capture", &Settings::capture_annotate_hotkey },
};
static_assert(std::size(kRows) == static_cast<size_t>(Slot::extra));
const Row & row(Slot slot) { return kRows[static_cast<size_t>(slot)]; }

constexpr Binding kEscape{ .key = key::escape, .press = Press::tap };

}  // namespace

std::string name_of(Slot slot) {
    const auto i = extra_index(slot);
    return i ? std::format("Extra shortcut {}", *i + 1) : std::string(row(slot).name);
}

std::optional<Binding> keys_of(const Settings & s, Slot slot) {
    const auto & extra = s.extra_dictation_hotkeys;
    if (const auto i = extra_index(slot)) return *i < extra.size() ? std::optional(extra[*i]) : std::nullopt;
    if (slot == Slot::dictation) return s.hotkey;
    if (slot == Slot::cancel) return s.cancel_hotkey.escape ? kEscape : s.cancel_hotkey.custom;
    return s.*row(slot).keys;
}

void set_keys(Settings & s, Slot slot, const std::optional<Binding> & keys) {
    auto & extra = s.extra_dictation_hotkeys;
    if (const auto i = extra_index(slot)) {
        const bool there = *i < extra.size();
        if (keys) there ? void(extra[*i] = *keys) : extra.push_back(*keys);
        else if (there) extra.erase(extra.begin() + static_cast<ptrdiff_t>(*i));
    } else if (slot == Slot::dictation) s.hotkey = keys.value_or(Binding::dictation());
    else if (slot == Slot::cancel) s.cancel_hotkey = keys == kEscape ? CancelKey{} : CancelKey{ .escape = false, .custom = keys };
    else s.*row(slot).keys = keys;
}

std::string taken_by(const Settings & s, const Binding & keys, Slot self) {
    for (Slot slot{}; slot < extra_slot(s.extra_dictation_hotkeys.size()); slot = static_cast<Slot>(std::to_underlying(slot) + 1))
        if (const auto other = keys_of(s, slot); other && slot != self && other->conflicts(keys)) return name_of(slot);
    return {};
}

}  // namespace cex
