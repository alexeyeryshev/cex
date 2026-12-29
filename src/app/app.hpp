// All parts of the app, and what connects them. Main thread only.
//
//     Process process;
//     App app(process, commands, { .hidden = true });
//     process.run();
//
// The parts do not know each other. Each part has signals and hooks, and the functions `connect_...` join them. The order
// of the members is the order of the start. The destructor ends the work of each part in the opposite order.
#pragma once
#include "../annotate/annotate.hpp"
#include "../appearance/appearance.hpp"
#include "../audio/player.hpp"
#include "../calls/capsule_window.hpp"
#include "../capture/captures.hpp"
#include "../dictation/retranscriber.hpp"
#include "../dictation/service.hpp"
#include "../drop/transcriber.hpp"
#include "../general/general.hpp"
#include "../hud/hud.hpp"
#include "../menu/menu.hpp"
#include "../migrate/hex.hpp"
#include "../net/local_api.hpp"
#include "../net/store_commands.hpp"
#include "../onboarding/onboarding.hpp"
#include "../picker/picker.hpp"
#include "../recording/editor.hpp"
#include "../recording/session.hpp"
#include "../router/picker.hpp"
#include "../scripting/scripting.hpp"
#include "../system/presence.hpp"
#include "../window/main_window.hpp"
#include "process.hpp"

namespace cex {

struct AppOptions {
    bool open_settings = false;  // Opens the main window.
    bool hidden        = false;  // Opens no window at the start.
    bool no_model      = false;  // Loads no speech model.
    bool no_hotkey     = false;  // Does not listen to the keyboard. For tests next to an app that the user needs.
};

class App : NoCopy {
  public:
    App(Process & process, Commands & commands, AppOptions options);

    Signal<> ended;  // The user wants to quit, and all work is complete. Destroy the app now.

    // The main window for a picture. No window opens.
    [[nodiscard]] std::unique_ptr<MainView> view() { return window_.view(); }

  private:
    // --- app.cpp: the start, the end, and what all parts share ---
    void               open_first_window();
    void               prune_history();
    void               update_dock_icon(bool opening = false);  // `opening`: a window shows next.
    void               quit();
    [[nodiscard]] bool busy() const;  // The app must not end now.
    // Connects a signal until the end of the app.
    template <class... A> void when(Signal<A...> & signal, std::type_identity_t<Fn<void(A...)>> f) { links_.push_back(signal.connect(std::move(f))); }

    // --- voice.cpp: dictation, models, and shortcuts ---
    void                  connect_voice();
    void                  connect_shortcuts();
    void                  start_shortcuts();  // Again after a change of the permissions.
    void                  end_dictation(const DictationResult & r);
    std::shared_ptr<void> listen(std::function<void(const AudioBlock &)> f);  // Opens the microphone until the result is destroyed.
    std::shared_ptr<void> watch_level(std::function<void(const AudioBlock &)> f) { return microphone_.open() ? listen(std::move(f)) : nullptr; }
    Task<>                transcribe_again(int64_t id, std::function<void(Result<uint32_t> ms)> done);

    // --- captures.cpp: pictures and movies of the screen, and annotations ---
    void                               connect_captures();
    PastePicker::Hooks                 picker_hooks();
    Annotate::Parts                    annotate_parts();
    [[nodiscard]] std::string          annotate_folder() const { return captures_.store.folder(CaptureKind::annotation); }
    [[nodiscard]] std::vector<Capture> annotations() const;
    void                               pick_session(const std::string & annotation);
    Task<>                             retry_deliveries();

    // --- windows.cpp: the main window, its pages, and the first-run guide ---
    void              open_window(std::optional<Tab> tab = {}, std::string_view row = {});  // Shows the guide if the user did not complete it.
    void              connect_guide();
    [[nodiscard]] Speech::State chosen_model() const;  // `failed` also while an older model still works.
    MainActions       main_actions();
    void              add_pages();
    Task<std::string> import_from_hex();  // Returns a note for the user.

    // --- menu.cpp: the icon in the menu bar ---
    [[nodiscard]] Activity activity() const;
    MenuState              menu_state();
    MenuActions            menu_actions();

    // --- commands.cpp: the control socket and the local API ---
    void connect_commands();
    void add_window_commands();
    void add_model_commands();
    void add_capture_commands();
    void update_local_api();

    Process &     process_;
    Commands &    commands_;
    AppOptions    options_;
    SettingsStore settings_{ data_path("settings.json") };
    HistoryStore  history_{ data_path("history.cexlog"), data_path("recordings") };
    Permissions   permissions_;
    Presence      presence_;

    // From the key to the text.
    Models                     models_{ settings_ };
    Speech                     speech_;
    Cleanup                    cleanup_;
    ModelKeeper                keeper_{ settings_, models_, speech_, cleanup_ };
    Microphone                 microphone_;
    Sounds                     sounds_{ settings_ };
    OtherAudioGuard            other_audio_{ data_path("other-audio.json") };
    std::unique_ptr<PasteHost> keys_out_ = mac_paste_host();
    Paster                     paster_{ *keys_out_ };
    Screen                     screen_;
    EventTap                   keys_in_;
    Dictation                  dictation_;
    Shortcuts                  shortcuts_{ keys_in_, dictation_ };
    Scripting                  scripts_;
    Retranscriber              again_{ settings_, history_, speech_, keeper_, dictation_ };
    FileTranscriber            files_;
    Player                     player_;
    std::optional<Correction>  correction_;  // The user corrected a word after a paste.
    std::shared_ptr<void>      files_model_, meeting_model_;  // A long job keeps the model in memory.

    // The screen.
    Captures               captures_{ settings_, permissions_ };
    annotate::RecordingInk movie_ink_;  // The drawing in a movie.
    RecordingSession       recording_;
    RecordingEditor        movie_editor_{ settings_ };
    Router                 router_;
    RouterPicker           router_picker_{ router_ };
    Annotate               annotate_{ annotate_parts() };

    // Meetings.
    Meetings      meetings_;
    Calls         calls_;
    CapsuleWindow capsule_{ settings_, calls_, meetings_ };

    // What the user sees.
    Hud            hud_;
    PastePicker    picker_;
    Updater        updater_;
    ShortcutEditor editor_{ settings_, shortcuts_ };
    MainWindow     window_;
    Onboarding     guide_{ settings_, models_, permissions_, { .speech = [this] { return chosen_model(); }, .load_model = [this] { keeper_.load(); } } };
    StatusItem     status_item_{ settings_, { .activity = [this] { return activity(); }, .menu = [this] { return menu_state(); } }, menu_actions() };

    // Other programs.
    std::optional<LocalApi> local_api_;

    bool                      quits_ = false;
    Clock::time_point         pruned_;
    Timer                     quit_timer_, dock_timer_;
    std::vector<Subscription> links_;
    Alive                     alive_;
};

}  // namespace cex
