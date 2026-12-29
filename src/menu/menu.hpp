// The icon in the menu bar, and its menu. Main thread only.
//
//     StatusItem item(settings, { .activity = [&] { ... }, .menu = [&] { ... } }, { .open = [&](Tab tab) { ... }, ... });
//     when(dictation.changed, [&](auto &) { item.refresh(); });   // Also for recordings, meetings, and calls.
//
// `refresh()` reads the `Activity`, which must be cheap, and changes the icon. The item sees the settings itself. The menu
// exists only while it is open: the item reads the `MenuState` when the user opens it. A timer runs only while the icon
// shows a time.
#pragma once
#include "../base/async.hpp"
#include "../system/apps.hpp"
#include "../system/clipboard.hpp"
#include "../ui/canvas.hpp"
#include "../ui/menu.hpp"
#include "../window/pane.hpp"

#ifdef __OBJC__
@class NSImage, NSMenu;
#endif

namespace cex {

// What the app does now.
struct Activity {
    // The same order as in `DictationStatus::Phase`.
    enum class Dictation : uint8_t { idle, listening, transcribing, error } dictation = Dictation::idle;
    std::optional<std::chrono::milliseconds> movie, meeting;  // The time of the screen recording and of the meeting, while they record.
    bool busy_meeting = false;                                // A meeting starts, records, or becomes text.
    bool call         = false;                                // A call that the user can record.
    std::string_view warning = {};                            // Of the meeting: "Microphone is silent".
};

// What the menu shows, besides the settings.
struct MenuState {
    enum class Model : uint8_t { ready, loading, failed };
    struct Choice {
        std::string id, name;
        bool        selected = false;
    };
    struct Event {
        std::string title, start, link;  // "Standup", "in 5m", and the address of the call, or nothing.
    };
    struct Capture {
        std::string                path, size;  // "2 KB"
        int64_t                    modified_ms = 0;
        bool                       movie       = false;
        std::shared_ptr<ui::Image> picture     = {};  // The item fills it, also while the menu is open.
    };
    Activity                 activity = {};  // The item sets it.
    bool                     paused = false, secure_input = false, starts_at_login = false;
    Model                    model = Model::ready;  // Of the selected model.
    std::vector<Choice>      models, microphones;
    std::string              last;         // The last text, or nothing.
    std::vector<std::string> transcripts;  // The newest first. The menu shows five.
    std::vector<Event>       events;       // The next ones. The menu shows three.
    std::vector<Capture>     captures;     // The newest first. The menu shows three.
    std::string              update;       // `UpdateLabels::menu`. Without a text, there is no item.
    bool                     can_update = false;
};

// What the items do. Each action runs after the menu closed.
struct MenuActions {
    std::function<void(Tab)>                      open;  // The main window.
    std::function<void()>                         toggle_dictation, transcribe_file, paste_last, open_picker, toggle_pause, press_update, quit, record_meeting, stop_meeting, copy_meeting, stop_movie;
    std::function<void()>                         capture_area, capture_window, capture_screen, copy_text, record_screen, annotate;
    std::function<void(const std::string & id)>   select_model;
    std::function<void(const std::string & path)> open_capture, copy_capture, pin_capture, restore_capture;  // The last one shows the card on the screen again.
    std::function<void(bool movies)>              open_folder;
    // The small picture of a capture, at most 72 pixels wide.
    std::function<void(const MenuState::Capture &, std::function<void(ui::Image)> done)> picture;

    // These have a default. A test sets others.
    std::function<void(const std::string &)> copy               = [](const std::string & text) { clipboard::copy(text); };
    std::function<void(const std::string &)> open_url           = cex::open_url;
    std::function<void(bool)>                set_starts_at_login = [](bool on) { in_background([on] { (void)cex::set_starts_at_login(on); }); };
};

// "Ready · Parakeet Unified EN 0.6B"
std::string               status_line(const MenuState & state);
std::vector<ui::MenuItem> menu_items(SettingsStore & settings, const MenuState & state, const MenuActions & actions);

// The icon and the text next to it.
struct StatusLook {
    enum class Icon : uint8_t { idle, recording, movie, call, error } icon = Icon::idle;
    std::string title;  // " 01:23"
    bool        visible = true;
    bool        grail   = true;  // The glyph is the one of the app icon: the grail, or a hexagon for the others.
    bool        operator==(const StatusLook &) const = default;
};
StatusLook status_look(const Settings & settings, const Activity & activity);
#ifdef __OBJC__
NSImage * status_image(const StatusLook & look);
#endif

class StatusItem : NoCopy {
  public:
    struct Source {
        std::function<Activity()>  activity;
        std::function<MenuState()> menu;
    };
    StatusItem(SettingsStore & settings, Source source, MenuActions actions);
    ~StatusItem();
    void refresh();
#ifdef __OBJC__
    [[nodiscard]] NSMenu * menu() const;  // For tests.
#endif

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace cex
