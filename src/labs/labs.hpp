// The Labs page: settings that most people do not need.
#pragma once
#include "../store/settings.hpp"
#include "../window/pane.hpp"

namespace cex {

class LabsPane final : public Pane {
  public:
    explicit LabsPane(SettingsStore & settings) : settings_(settings) {}
    void                                draw(ui::Ui & ui, ui::Rect page) override;
    void                                hidden() override { note_.clear(); }
    [[nodiscard]] std::vector<Findable> findable() const override;

  private:
    // What the user types. The settings get the clean text.
    struct Draft {
        std::string text;
        bool        editing = false;
    };
    SettingsStore & settings_;
    std::string     note_;
    Draft           signature_, phrase_;

    void change(ui::Ui & ui, const std::function<void(Settings &)> & f);
    void more_rows(ui::Card & c, bool Settings::* on);
    void gap_row(ui::Card & c);
    void field(ui::Card & c, const ui::RowText & t, std::string_view placeholder, Draft & draft, std::string Settings::* to, size_t max_bytes);
    void reset();
};

}  // namespace cex
