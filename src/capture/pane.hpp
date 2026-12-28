// The Captures page: the list of all captures, and their settings.
//
//     window.add(Tab::captures, [&] {
//         auto pane = std::make_unique<CapturesPane>(captures, shortcut_editor);
//         pane->above_list = [&](ui::Column & c) { router_picker.draw(c); };   // The card that sends an annotation.
//         return pane;
//     });
#pragma once
#include "../window/pane.hpp"
#include "../window/shortcuts.hpp"
#include "captures.hpp"

namespace cex {

class CapturesPane final : public Pane {
  public:
    CapturesPane(Captures & captures, ShortcutEditor & shortcuts);

    void draw(ui::Ui & ui, ui::Rect page) override;
    void shown() override { load(); }
    void hidden() override;
    void refresh() override { load(); }
    [[nodiscard]] std::vector<Findable> find(std::string_view query) const override;
    void show_list();  // Closes the settings.

    std::function<void(ui::Column &)> above_list = [](ui::Column &) {};

  private:
    struct Small {
        int64_t   modified_ms = 0;
        ui::Image image;
    };
    void   load();   // Reads the list again. The selected file stays selected.
    [[nodiscard]] std::vector<size_t> filtered() const;
    void   filter(int index);
    void   header(ui::Ui & ui, ui::Rect page);
    void   list(ui::Column & c);
    void   rail(ui::Ui & ui, ui::Rect r);
    void   row(ui::Ui & ui, ui::Rect r, size_t index);
    void   tile(ui::Ui & ui, ui::Rect r, const Capture & item);
    void   settings(ui::Column & c);
    Task<> load_picture_of(Capture item);

    Captures &                             captures_;
    ShortcutEditor &                       shortcuts_;
    std::vector<Capture>                   items_;
    mutable std::vector<Capture>           searched_;  // The list for the quick find.
    size_t                                 selected_ = 0;
    int                                    filter_   = 0;
    bool                                   settings_ = false, reveals_ = false;  // `reveals_`: scroll to the selected row.
    std::optional<std::pair<float, float>> show_;      // Scroll to this part of the page.
    std::function<void()>                  act_;       // What the user pressed. It can change the list, so it waits.
    std::unordered_map<std::string, Small> small_;     // Pictures of the rows that the user saw.
    int                                    loads_  = 0, failed_ = 0;
    bool                                   delivers_ = false;
    std::string                            note_;
    std::shared_ptr<void>                  watch_;     // While the page shows that the permission is missing.
    std::array<Subscription, 3>            changed_;
    Alive                                  alive_;
};

}  // namespace cex
