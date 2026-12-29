// The paste picker: a panel with the recent dictations, captures, and annotations. It takes the keyboard but not the
// focus, so the app in front stays there and gets what the user selects. The window exists only while the picker is open.
//
//     PastePicker picker(history, {
//         .captures   = [&] { return a PickItem::file(...) for each capture, and a PickItem::annotation(...) for each annotation; },
//         .paste_text = [&](std::string text, const AppInfo & to) { paster.paste({ .text = std::move(text), .app = to.bundle_id }); },
//         .paste_file = [&](std::string path, const AppInfo & to) { paster.paste({ .file = std::move(path), .app = to.bundle_id }); },
//     });
//     Subscription keys = shortcuts.add({                                       // A press also closes the picker.
//         .keys   = [&] { return settings->paste_last_hotkey; },
//         .tapped = [&] { picker.is_open() ? picker.close() : void(picker.paste_latest()); },
//         .held   = [&] { picker.toggle(); },
//     });
#pragma once
#include "../system/apps.hpp"
#include "card.hpp"

namespace cex {

class PastePicker : NoCopy {
  public:
    struct Hooks {
        std::function<std::vector<PickItem>()>                    captures;  // In any order.
        std::function<void(std::string text, const AppInfo & to)> paste_text;
        std::function<void(std::string path, const AppInfo & to)> paste_file;
    };
    PastePicker(const HistoryStore & history, Hooks hooks, bool windows = true) : history_(history), hooks_(std::move(hooks)), windows_(windows) {}

    bool               open();  // False if there is nothing to paste.
    void               close() { hide(true); }
    bool               toggle() { return is_open() ? close(), true : open(); }
    [[nodiscard]] bool is_open() const { return panel_ != nullptr; }
    // Pastes the newest dictation, capture, or annotation. False if there is nothing to paste.
    bool paste_latest();
    // The last dictation. `paste_latest` needs it if the user does not keep a history.
    void remember(std::string text) { last_ = { .at_ms = now_ms(), .text = std::move(text) }; }

    [[nodiscard]] PasteCard * card();  // For a test, which uses no windows. Null if the picker is closed.

  private:
    struct Panel;
    [[nodiscard]] std::vector<PickItem> items() const;
    void                                act(PasteCard::Action a, const PickItem & item);
    void                                hide(bool animated);
    Task<>                              paste_after_close(PickItem item, AppInfo to);
    Task<>                              paste(PickItem item, AppInfo to);

    const HistoryStore &   history_;
    Hooks                  hooks_;
    bool                   windows_;
    PickItem               last_;
    std::shared_ptr<Panel> panel_;
    Alive                  alive_;
};

}  // namespace cex
