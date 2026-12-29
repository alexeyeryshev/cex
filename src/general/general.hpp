// The General page: the permissions, the dictation shortcut, the speech model, the microphone, and the behavior of the app.
//
//   window.add(Tab::general, [&] { return std::make_unique<GeneralPane>(settings, models, shortcut_editor, GeneralActions{ ... }); });
//   window.refresh();   // After a change of the permissions, the speech engine, the microphones, or an update.
#pragma once
#include "../asr/speech.hpp"
#include "../audio/microphone.hpp"
#include "../models/models.hpp"
#include "../system/apps.hpp"
#include "../system/permissions.hpp"
#include "../update/updater.hpp"
#include "../window/pane.hpp"
#include "../window/shortcuts.hpp"
#include "stage.hpp"

namespace cex {

// What the page needs from other modules.
struct GeneralActions {
    std::function<bool(Permission)>        granted = [](Permission) { return true; };
    std::function<void(Permission)>        allow   = [](Permission) {};       // Asks the user, or opens the System Settings.
    std::function<std::shared_ptr<void>()> watch   = [] { return nullptr; };  // Looks for a new permission until the result ends.
    ControlList                            control = {};                         // Where the user allows this app to paste.
    std::function<std::optional<AppInfo>()> hex = [] { return std::nullopt; };   // The official app, if it runs now.
    std::function<void(int pid)>            quit = quit_app;

    std::function<Speech::State()> speech        = [] { return Speech::State::empty; };
    std::function<bool(const std::string & path)>     uses_model = [](const auto &) { return false; };  // This model is in memory, or it starts now.
    std::function<Result<>(const std::string & path)> trash      = trash_file;
    std::function<bool()>          cleanup_ready = [] { return true; };
    std::function<Inputs()>        microphones   = [] { return Inputs{}; };
    // The peak of each audio block, until the result ends. Null while the microphone is closed: the page must not open it.
    std::function<std::shared_ptr<void>(std::function<void(float peak)>)> listen = [](const auto &) { return nullptr; };
    std::function<void(Sound)>                                            preview = [](Sound) {};

    std::function<bool()>         starts_at_login     = cex::starts_at_login;
    std::function<Result<>(bool)> set_starts_at_login = cex::set_starts_at_login;  // The page calls it on another thread.
    std::function<UpdateLabels()> update              = [] { return UpdateLabels{}; };  // Without a menu text, the app has no updates.
    std::function<void()>         press_update = [] {}, run_setup = [] {};
    std::function<bool()>         can_import = [] { return false; };  // This Mac has data of Hex 3 or Hex 4.
    std::function<void(std::function<void(const std::string & note)> done)> import_hex = [](const auto &) {};
};

class GeneralPane final : public Pane {
  public:
    GeneralPane(SettingsStore & settings, Models & models, ShortcutEditor & shortcuts, GeneralActions actions)
        : settings_(settings), models_(models), shortcuts_(shortcuts), actions_(std::move(actions)) {}
    void                                draw(ui::Ui & ui, ui::Rect page) override;
    void                                shown() override;
    void                                hidden() override;
    void                                refresh() override;
    [[nodiscard]] std::vector<Findable> findable() const override;

  private:
    enum class List : uint8_t { none, model, language, microphone, submit, sound };
    enum class Click : uint8_t { none, select, remove };

    SettingsStore &  settings_;
    Models &         models_;
    ShortcutEditor & shortcuts_;
    GeneralActions   actions_;

    List                  open_ = List::none;  // The list that shows its rows.
    std::string           note_;
    std::string           asks_;  // The path of a model: the user pressed its button for the Trash one time.
    Inputs                inputs_;
    std::optional<AppInfo> hex_;  // It runs next to this app.
    Timer                 hex_ends_;
    bool                  at_login_ = false, sets_login_ = false;  // `sets_login_`: macOS makes the change now.
    float                 level_    = 0;  // Of the microphone.
    HeldKeys              held_;
    std::shared_ptr<void> watch_, listener_;
    Subscription          on_models_, on_editor_, on_key_;
    Alive                 alive_;

    [[nodiscard]] Binding stage() const;  // The shortcut that the keys show.
    void                  press(const KeyEvent & e);
    void                  hear(float peak);
    void                  look_for_hex();

    void change(ui::Ui & ui, const std::function<void(Settings &)> & f);
    void toggle(ui::Card & c, const ui::RowText & t, bool Settings::* on);  // A row that changes one setting.
    Task<> set_login(bool on);
    void permissions(ui::Column & c);
    void shortcut(ui::Card & c);
    void inputs(ui::Card & c);
    void preferences(ui::Card & c);
    void output(ui::Card & c);
    void more_shortcuts(ui::Card & c);
    void extra_shortcuts(ui::Card & c);
    void setup(ui::Card & c);

    void press_row(ui::Card & c, Slot slot, Binding keys);  // How the user presses the keys: a hold or a tap.
    // A shortcut with the button that changes it. Returns true after a click on the symbol at the end.
    bool keys_row(ui::Card & c, Slot slot, const ui::RowText & t, std::string_view keys, std::string_view symbol, std::string_view tooltip);

    ui::Rect head(ui::Card & c, List list, const ui::RowText & t, std::optional<ui::Color> dot = {});
    void     model(ui::Card & c);
    void     models(ui::Card & c);
    Click    installed(ui::Card & c, const Model & m, bool selected);
    void     offer(ui::Card & c, const ModelOffer & o);
    void     microphone(ui::Card & c);
    void     submit(ui::Card & c);
    void     cleanup(ui::Card & c);
};

// The text for an AI agent that explains how it reads the dictations and the meetings.
std::string agent_prompt();

}  // namespace cex
