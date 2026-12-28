#include "shortcuts.hpp"

#include "../base/text.hpp"
#include "../ui/page.hpp"
#include "pane.hpp"

namespace cex {
namespace {

struct SlotInfo {
    Slot                             slot;
    std::string_view                 name, title;  // For a note, and for the list.
    std::optional<Binding> Settings::* keys = nullptr;
};
constexpr SlotInfo kSlots[] = {
    { Slot::dictation, "Primary shortcut", "Dictate" },
    { Slot::paste_last, "Paste last", "Paste last transcript (hold for picker)", &Settings::paste_last_hotkey },
    { Slot::cancel, "Cancel dictation", "Cancel active dictation" },
    { Slot::area, "Capture area", "Capture area screenshot", &Settings::capture_area_hotkey },
    { Slot::window, "Capture window", "Capture window screenshot", &Settings::capture_window_hotkey },
    { Slot::screen, "Capture screen", "Capture full screen", &Settings::capture_screen_hotkey },
    { Slot::text, "Capture OCR", "Copy text from screen (OCR)", &Settings::capture_text_hotkey },
    { Slot::record, "Capture recording", "Record screen", &Settings::capture_record_hotkey },
    { Slot::annotate, "Annotate capture", "Annotate screen", &Settings::capture_annotate_hotkey },
};
const SlotInfo & info(Slot slot) { return kSlots[static_cast<size_t>(slot)]; }

constexpr Binding          kEscape{ .key = key::escape, .press = Press::tap };
constexpr std::string_view kUnset = "Not set";

std::optional<Binding> keys_of(const Settings & s, Slot slot) {
    if (slot == Slot::dictation) return s.hotkey;
    if (slot == Slot::cancel) return s.cancel_hotkey.escape ? kEscape : s.cancel_hotkey.custom;
    return s.*info(slot).keys;
}

}  // namespace

ShortcutEditor::ShortcutEditor(SettingsStore & settings, Shortcuts & shortcuts, Fn<Clock::time_point()> now)
    : settings_(settings), shortcuts_(shortcuts), now_(std::move(now)), on_keys_(shortcuts.changed.connect([this] { changed(); })) {}

void ShortcutEditor::record(Slot slot) {
    if (slot_ == slot) return stop();
    slot_        = slot;
    note_        = slot == Slot::dictation ? "" : std::format("Press a key shortcut for {} (Esc to cancel)", info(slot).name);
    from_window_ = shortcuts_.start() == KeySource::Access::none;
    shortcuts_.record(slot == Slot::dictation ? settings_->hotkey.press : Press::tap, [this](ShortcutRecorder::Done d) { finish(d); });
}
void ShortcutEditor::stop() {
    note_.clear();
    std::exchange(slot_, {}) ? shortcuts_.stop_recording() : changed();
}
void ShortcutEditor::clear(Slot slot) { stop(), store(slot, {}); }
void ShortcutEditor::reset(Slot slot) {
    stop();
    Binding dictation = Binding::dictation();
    dictation.press   = settings_->hotkey.press;
    store(slot, slot == Slot::dictation    ? dictation
                : slot == Slot::cancel     ? kEscape
                : slot == Slot::paste_last ? Binding::paste_last()
                                           : std::optional<Binding>());
}

Mods                   ShortcutEditor::keys() const { return shortcuts_.recorder().peak(); }
std::optional<Binding> ShortcutEditor::binding(Slot slot) const { return keys_of(*settings_, slot); }
std::string            ShortcutEditor::text(Slot slot) const {
    const auto keys = binding(slot);
    if (!keys) return std::string(kUnset);
    return keys == kEscape ? keys->keys() : keys->gesture();
}

void ShortcutEditor::finish(const ShortcutRecorder::Done & d) {
    using enum ShortcutRecorder::Done::Kind;
    const Slot slot = *std::exchange(slot_, {});
    ended_          = now_();
    note_.clear();
    if (d.kind == use_default) return reset(slot);
    if (d.kind == ShortcutRecorder::Done::Kind::binding && slot != Slot::dictation && !d.binding.key) note_ = std::format("{} requires a key (not a bare modifier)", info(slot).name);
    else if (d.kind == ShortcutRecorder::Done::Kind::binding && store(slot, d.binding)) recorded(slot);
    changed();
}
bool ShortcutEditor::store(Slot slot, const std::optional<Binding> & keys) {
    const auto saved = settings_.update([&](Settings & s) {
        if (slot == Slot::dictation) s.hotkey = keys.value_or(Binding::dictation());
        else if (slot == Slot::cancel) s.cancel_hotkey = keys == kEscape ? CancelKey{} : CancelKey{ .escape = false, .custom = keys };
        else s.*info(slot).keys = keys;
    });
    const auto name = info(slot).name;
    if (!saved) note_ = std::format("Could not save {} shortcut", name);
    else if (slot != Slot::dictation) note_ = keys ? std::format("{}: {}", name, text(slot)) : std::format("Cleared {} shortcut", name);
    changed();
    return saved.has_value();
}

bool ShortcutEditor::takes(const ui::Event & e) {
    const bool press = e.kind == ui::Event::Kind::key;
    if (!press && e.kind != ui::Event::Kind::modifiers) return false;
    // The event tap is faster than the window. So the key that ended the recording arrives here a moment later.
    if (!slot_) return press && now_() < ended_ + 300ms;
    if (from_window_) shortcuts_.handle({ .kind = press ? KeyEvent::Kind::down : KeyEvent::Kind::modifiers, .key = e.key, .mods = e.mods, .repeat = e.repeat, .time = now_() });
    return true;
}

// --- The sheet --------------------------------------------------------------------------------------------------

std::vector<ShortcutLine> shortcut_lines(const Settings & s, std::string_view filter) {
    struct Section {
        std::string               title;
        std::vector<ShortcutLine> lines;
    };
    Section global{ "Global", {} };
    for (const SlotInfo & i : kSlots) {
        const auto keys = keys_of(s, i.slot);
        global.lines.push_back({ std::string(i.title), keys ? keys->chord() : "", i.slot });
    }
    constexpr std::string_view kPress[] = { "hold", "tap", "auto", "double-tap" };
    global.lines[0].title += std::format(" ({})", kPress[static_cast<size_t>(s.hotkey.press)]);
    global.lines.push_back({ "Quit Cex", "⌘Q" });

    Section navigation{ "Navigation",
                        { { "Quick Find", "⌘K" }, { "Keyboard Shortcuts", "⌘/" }, { "Search pane or Find", "⌘F" }, { "Open General settings", "⌘," }, { "Close window", "⌘W" } } };
    for (const TabInfo & t : kTabs) navigation.lines.push_back({ std::format("Go to {}", t.title), std::format("⌘{}", static_cast<int>(t.tab) + 1) });

    const Section sections[] = {
        std::move(global),
        std::move(navigation),
        { "History",
          { { "Copy selected transcript", "⌘C" }, { "Copy selected (quick)", "Return" }, { "Cycle Final / Raw / Diff", "⌘D" }, { "Play or stop recording", "Space" },
            { "Re-transcribe recording", "⌘R" }, { "Undo re-transcription", "⌘Z" }, { "Delete transcript", "⌘⌫" }, { "Move selection", "↑ / ↓" },
            { "Jump to top or bottom", "Home / End" } } },
        { "Meetings", { { "Open selected meeting", "Return" }, { "Copy transcript Markdown", "⌘C" }, { "Delete meeting (twice to confirm)", "⌘⌫" }, { "Back / cancel rename", "Esc" } } },
        { "Other Panes",
          { { "Captures: open or copy", "Return / ⌘C" }, { "Captures: move to Trash", "⌘⌫" }, { "Vocabulary & Modes: next field", "Tab" }, { "Vocabulary & Modes: add entry", "Return" },
            { "Vocabulary & Modes: clear / blur", "Esc" }, { "Quick Find / Shortcuts: close", "Esc" } } },
    };
    std::vector<ShortcutLine> out;
    const std::string         wanted = lower(trim(filter));
    const auto                has    = [&](std::string_view text) { return lower(text).contains(wanted); };
    for (const Section & section : sections) {
        const size_t header = out.size();
        out.push_back({ .title = section.title, .header = true });
        for (const ShortcutLine & l : section.lines)
            if (has(section.title) || has(l.title) || has(l.keys.empty() ? kUnset : l.keys)) out.push_back(l);
        if (out.size() == header + 1) out.pop_back();
    }
    return out;
}

bool shortcut_sheet(ui::Ui & ui, const Settings & s, ShortcutEditor & editor, std::string & filter) {
    using namespace ui;
    constexpr float kRow = 34, kHeader = 26;
    const auto [w, h]    = ui.size();
    const Size    size{ std::clamp(w - 48, 320.f, 540.f), std::clamp(h - 64, 260.f, 508.f) };
    const Rect    card{ (w - size.w) / 2, std::max((h - size.h) * 0.44f, 24.f), size.w, size.h };
    const Theme & t = ui.theme();
    Canvas &      c = ui.canvas();
    bool          closed = false;
    const bool    outside = ui.sheet(card, [&] {
        const bool recording = editor.recording().has_value();
        const auto field     = sheet_field(ui, card, "keyboard", filter, "Filter keyboard shortcuts…", !recording);
        if (field.cancelled || ui.key(key::escape)) filter.empty() ? void(closed = true) : filter.clear();
        const auto lines = shortcut_lines(s, filter);
        if (lines.empty()) c.text({ card.x, card.y + 50 + (card.h - 84) * 0.42f - 10, card.w, 20 }, "No matching shortcuts", {}, t.text3, Align::center);

        const auto    by_filter = ui.scope(filter);  // A new filter starts at the top.
        const Rect    list{ card.x + 1, card.y + 50, card.w - 2, card.h - 84 };
        ScrollState & scroll = ui.scroll_area(list, [&](Rect r) {
            float y       = r.y + 4;
            bool  touched = false;  // The row before has a background.
            for (size_t i = 0; i < lines.size(); ++i) {
                const ShortcutLine & l = lines[i];
                const Rect           row{ card.x + 8, y, card.w - 16, l.header ? kHeader : kRow };
                y += row.h;
                if (l.header) {
                    c.text({ row.x + 8, row.y + row.h * 0.62f - 10, row.w, 21 }, l.title, { .size = size::micro, .weight = Weight::semibold }, t.text2);
                    continue;
                }
                const bool  active = l.slot && editor.recording() == l.slot;
                const Touch touch  = ui.touch(row, { .label = l.title, .value = l.keys, .role = l.slot ? "button" : "text", .enabled = l.slot.has_value() });
                touched            = active || touch.hover;
                if (touched) c.fill(row.inset(0, 1), active ? t.list_selection : t.row_hover, size::badge_radius);
                else if (i + 1 < lines.size() && !lines[i + 1].header) c.hairline(row.x + 8, row.bottom(), row.w - 16, t.separator);
                c.text({ row.x + 8, row.y, row.w - 16, row.h + 1 }, l.title, {}, t.text);

                const std::string_view keys = active ? "Press shortcut…" : l.keys.empty() ? kUnset : l.keys;
                const bool             set  = active || !l.keys.empty();
                const Font             font{ .size = size::micro, .weight = set ? Weight::medium : Weight::regular };
                const Rect             chip = row.at_right({ std::max(text_width(keys, font) + 16, l.keys.empty() ? 52.f : 26.f), 22 }, 8);
                c.box(chip, active ? tint(t.card, t.accent, 0.18f) : touch.hover ? t.button_hover : fade(t.well, set ? 1 : 0.6f), { active ? t.accent : t.card_rim }, 5);
                c.text({ chip.x, chip.y, chip.w, chip.h + 1 }, keys, font, active ? t.accent_ink : set || touch.hover ? t.text : t.text3, Align::center);
                if (touch.clicked) editor.record(*l.slot);
            }
            return y + 12 - r.y;
        });
        ui.scroll_keys(scroll, kRow);
        // A thin bar tells that the list has more lines.
        if (const float more = scroll.content - list.h; more > 0) {
            const float length = std::max(list.h * list.h / scroll.content, 28.f);
            c.fill({ card.right() - 6, list.y + 4 + (list.h - 8 - length) * scroll.offset / more, 3, length }, t.switch_off, 1.5f);
        }
        sheet_hint(ui, card, recording ? "Press a new shortcut   Esc Cancel" : "Click a global shortcut to change it   ↑/↓ Scroll   Esc Close");
    });
    if (closed || outside) return true;
    ui.redraw_sheet(card);
    return false;
}

}  // namespace cex
