// The shortcuts that the user can change, and the sheet with all shortcuts of the app (⌘/).
//
//   ShortcutEditor editor(settings, shortcuts);
//   editor.record(Slot::paste_last);        // The next keys are the new shortcut. A second call stops the recording.
//   editor.text(Slot::paste_last);          // "Tap ⌥ ⇧ V", "Esc", or "Not set".
#pragma once
#include "../input/shortcuts.hpp"
#include "../store/settings.hpp"
#include "../ui/ui.hpp"

namespace cex {

enum class Slot : uint8_t { dictation, paste_last, cancel, area, window, screen, text, record, annotate };

class ShortcutEditor : NoCopy {
  public:
    ShortcutEditor(SettingsStore & settings, Shortcuts & shortcuts, Fn<Clock::time_point()> now = Clock::now);

    void record(Slot slot);
    void stop();            // Ends the recording without a change, and removes the note.
    void clear(Slot slot);  // The slot has no shortcut.
    void reset(Slot slot);  // The slot has the default shortcut.
    void toggle_pause() { shortcuts_.toggle_pause(); }  // In a pause, the app ignores all shortcuts.
    [[nodiscard]] bool paused() const { return shortcuts_.paused(); }
    // For a view that shows what the user holds.
    [[nodiscard]] Subscription on_key(Fn<void(const KeyEvent &)> f) { return shortcuts_.seen.connect(std::move(f)); }

    [[nodiscard]] std::optional<Slot>    recording() const { return slot_; }
    [[nodiscard]] Mods                   keys() const;  // All modifiers of this recording.
    [[nodiscard]] std::optional<Binding> binding(Slot slot) const;
    [[nodiscard]] std::string            text(Slot slot) const;
    // What the user must do now, or the result of the last change. A page shows it.
    [[nodiscard]] const std::string & note() const { return note_; }

    // The window asks this first for each event. True: the event belongs to the recording.
    bool takes(const ui::Event & e);

    Signal<>     changed;
    Signal<Slot> recorded;  // The user pressed a new shortcut.

  private:
    SettingsStore &         settings_;
    Shortcuts &             shortcuts_;
    Fn<Clock::time_point()> now_;
    std::optional<Slot>     slot_;
    bool                    from_window_ = false;  // The app has no permission for the event tap.
    Clock::time_point       ended_{};
    std::string             note_;
    Subscription            on_keys_;

    void finish(const ShortcutRecorder::Done & d);
    bool store(Slot slot, const std::optional<Binding> & keys);
};

// One line of the sheet.
struct ShortcutLine {
    std::string         title, keys;  // Without keys: a shortcut that the user did not set, or a header.
    std::optional<Slot> slot   = {};  // The user can change it.
    bool                header = false;
};
// All shortcuts that contain the text. The title of a section finds the whole section.
std::vector<ShortcutLine> shortcut_lines(const Settings & s, std::string_view filter);

// Draws the sheet. Returns true when the user closes it.
bool shortcut_sheet(ui::Ui & ui, const Settings & s, ShortcutEditor & editor, std::string & filter);

}  // namespace cex
