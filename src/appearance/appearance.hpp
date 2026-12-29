// The Appearance page: the pill as it is during a dictation, the settings of the HUD, the theme, and the icon of the app.
//
//   Hud hud(settings, [&] { return can_stream(models, *settings); });
//   window.add(Tab::appearance, [&] { return std::make_unique<AppearancePane>(settings, models, hud, listen); });
//   show_in_dock(settings->app_icon);   // When the app gets its Dock icon, and after a change of the setting.
#pragma once
#include "../base/paths.hpp"
#include "../hud/hud.hpp"
#include "../models/models.hpp"
#include "../window/pane.hpp"

namespace cex {

// True if the words can show during the recording: the selected model writes them, or a small second model does.
bool can_stream(const Models & models, const Settings & s);
// Why Live Words do not work, or what limits them. Empty if all is well.
std::string_view live_words_note(const Models & models, const Settings & s);

// True if the Dock can still show the icon of an older copy of the app.
bool dock_can_be_wrong(const std::string & program = executable_dir() + "/cex-app");
// Gives the icon to the Dock and to the app switcher. The grail is the icon of the bundle, so macOS needs it only if the Dock can be wrong.
void show_in_dock(AppIcon icon, bool always = dock_can_be_wrong());

class AppearancePane final : public Pane {
  public:
    // Gives the blocks of the microphone to the function until the result ends.
    using Listen = std::function<std::shared_ptr<void>(std::function<void(const AudioBlock &)>)>;
    // The page listens only if the user keeps the microphone open all the time. Without a result, the pill moves with a voice that is not real.
    AppearancePane(SettingsStore & settings, Models & models, Hud & hud, Listen listen = [](const auto &) { return nullptr; });

    void                                draw(ui::Ui & ui, ui::Rect page) override;
    void                                shown() override;
    void                                hidden() override;
    [[nodiscard]] std::vector<Findable> findable() const override;

  private:
    enum class Style : uint8_t { words, waveform, off };
    struct Open;  // What exists only while the page shows.

    SettingsStore &       settings_;
    Models &              models_;
    Hud &                 hud_;
    Listen                listen_;
    std::shared_ptr<Open> open_;
    std::string           note_;
    std::array<Subscription, 2> changes_;

    [[nodiscard]] bool      words() const;  // The user wants Live Words, also while the HUD is off.
    [[nodiscard]] Style     style() const;
    [[nodiscard]] hud::Mode mode() const;   // What the stage and the preview show.

    void change(ui::Ui & ui, const std::function<void(Settings &)> & f);
    void play(ui::Ui & ui);
    void step(float dt);

    void stage(ui::Column & c);
    void pill(ui::Card & c);
    void scopes(ui::Card & c);
    void icons(ui::Column & c);
    void plate(ui::Ui & ui, ui::Point center);
};

}  // namespace cex
