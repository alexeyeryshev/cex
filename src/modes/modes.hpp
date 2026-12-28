// The Modes page: a style and output rules for groups of apps and websites, and the personal commands. A personal
// command is a phrase that inserts a text.
//
//     window.add(Tab::modes, [&] { return std::make_unique<ModesPane>(settings); });
#pragma once
#include "../store/settings.hpp"
#include "../ui/add_bar.hpp"
#include "../window/pane.hpp"

namespace cex {

// Where a mode works, from a list with commas: "Slack, com.apple.Notes, github.com". A name with a dot is a website,
// except the ID of an app such as "com.apple.Notes". "app:" and "host:" before a name say what it is.
struct Places {
    std::vector<std::string> apps, hosts;
    bool                     operator==(const Places &) const = default;
};
Places parse_places(std::string_view text);
// "Slack, github.com · de · 2 rules"
std::string summary_of(const Mode & mode);

class ModesPane final : public Pane {
  public:
    explicit ModesPane(SettingsStore & settings) : settings_(settings) {}
    void draw(ui::Ui & ui, ui::Rect page) override;
    void hidden() override { note_.clear(); }

  private:
    SettingsStore &                 settings_;
    bool                            commands_ = false;  // The open tab.
    ui::FieldPair                   fields_;
    std::string                     note_;    // The last result or problem. Without one, the page shows a hint.
    std::function<void(Settings &)> change_;  // What the user clicked. It runs after the view, because the view reads the settings.
    uint64_t                        visit_ = 0;

    float modes(ui::Ui & ui, ui::Rect area);
    float commands(ui::Ui & ui, ui::Rect area);
    void  add_mode(ui::Ui & ui);
    void  add_command(ui::Ui & ui);
    void  clear(ui::Ui & ui);
    bool  save(ui::Ui & ui, const std::function<void(Settings &)> & change);
};

}  // namespace cex
