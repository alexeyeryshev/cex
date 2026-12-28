// The dictation of the user, from the key press to the text in the app in front.
//
//     Dictation dictation({ .settings = settings, .history = history, .microphone = microphone, ... });
//     Shortcuts shortcuts(event_tap, dictation);
//     auto a = dictation.changed.connect([&](const DictationStatus & s) { hud.show(s); });
//     auto b = dictation.finished.connect([&](const DictationResult & r) { if (r.history_id) window.show_newest(); });
//
// The user feels the time from the release of the key to the paste. So the work starts as early as possible: the
// microphone and the models are ready, the recording becomes text at each pause, the clean-up model works in the tail, and
// the text before the caret and the old clipboard are known before the release. docs/features/dictation.md has the times.
//
// Main thread only. Between two dictations, no timer runs.
#pragma once
#include "../input/shortcuts.hpp"
#include "../media/media.hpp"
#include "../paste/auto_submit.hpp"
#include "../store/history.hpp"
#include "../system/permissions.hpp"
#include "../text/pipeline.hpp"
#include "../text/vocabulary.hpp"
#include "dictation.hpp"
#include "machine.hpp"
#include "model_keeper.hpp"

namespace cex {

class Dictation final : public DictationControl {
  public:
    // The other parts of the app. They must live longer than the dictation.
    struct Parts {
        SettingsStore &   settings;
        HistoryStore &    history;
        Microphone &      microphone;
        Speech &          speech;
        Cleanup &         cleanup;
        ModelKeeper &     models;
        Sounds &          sounds;
        OtherAudioGuard & other_audio;
        PasteHost &       host;
        Paster &          paster;
        Screen &          screen;
        Fn<uint64_t()>    activity;            // `KeySource::activity`
        Fn<Access()>      microphone_access;   // `permissions[Permission::microphone]`
        Fn<void()>        ask_for_microphone;  // `permissions.request(Permission::microphone)`
    };
    explicit Dictation(Parts parts);
    ~Dictation();

    // --- For the shortcuts ---

    [[nodiscard]] Take take() const override;
    void               start(bool hands_free, Time key) override;
    void               stop(Time key) override;
    void               cancel() override;
    void               typed() override { auto_submit_.cancel(); }
    void               clicked(Fn<void()> elsewhere) override;

    // --- For the menu, the HUD, and the control socket ---

    void toggle() { machine_.take().listening() ? stop(Clock::now()) : start(true, Clock::now()); }
    void keep_recording();  // The key can go up now.
    void undo_last();
    // The newest text, also of an earlier run of the app.
    [[nodiscard]] std::string last_text() const;
    // The next recording in the history keeps the sound of the microphone before the conversion to 16 kHz, at most 60 s.
    Result<> keep_original_sound(bool on);
    // Call it when the user changes the permission for the microphone.
    void               open_microphone();
    [[nodiscard]] bool busy() const { return take().active() || auto_submit_.waits() || parts_.paster.busy() || saving_; }  // The app must not end now.

    [[nodiscard]] const DictationStatus & status() const { return status_; }
    Signal<const DictationStatus &>       changed;
    Signal<const DictationResult &>       finished;   // The end of each dictation.
    Signal<const AudioBlock &>            audio;      // The sound of the recording.
    Signal<Cue>                           cue;        // The moments that the user can feel on the trackpad.
    Signal<const Correction &>            corrected;  // The user corrected a word directly after the paste.

    // The app can set these. `take_text` returns true if the text is an answer or a command for Cex. Then it is not pasted.
    Fn<bool(const std::string & text)>                                                  take_text;
    Fn<void(const std::string & script)>                                                prepare_script;
    Fn<Task<std::string>(std::string script, std::string text, const TextTarget & place)> run_script;
    std::chrono::milliseconds                                                             script_limit = 60s;  // Then the text comes without the script.

  private:
    struct Work;
    struct CleanText;
    struct Recording {
        std::vector<float> samples;
        int                rate;
    };

    void obey(Machine::Order order);
    void record();
    void prepare();
    void hear(const AudioBlock & block);
    void read(const std::string & live_text);
    void look_at(const AppInfo & app);
    void clean(Work & w, const std::string & raw);
    void announce(Time now);
    void play(Cue c);
    void fail(std::string message);
    void end(const DictationResult & result);
    void update();
    void set_timer();
    void paste(const TextAction & action, const Mode & mode, const Work & w, Time released);
    void keep_words();
    void keep_failed();
    // The sound for the history, if the user wants it.
    Recording take_recording(Work & w) const;
    // Returns the id of the entry, or 0. Without samples, the entry has no recording.
    int64_t write_history(Entry entry, Recording recording = {});

    Task<> read_text(std::shared_ptr<Work> w, int look);
    Task<> read_page(std::shared_ptr<Work> w, int look);
    Task<> follow_click(std::shared_ptr<Work> w, Fn<void()> elsewhere);
    Task<> complete(std::shared_ptr<Work> w);
    Task<std::string> transform(std::shared_ptr<Work> w, std::string script, std::string text);
    Task<> save(int64_t id, Recording recording);
    Task<> look_for_correction(std::string pasted, std::string app);

    Parts                       parts_;
    Machine                     machine_;
    std::shared_ptr<Work>       work_;  // The dictation that runs.
    AutoSubmit                  auto_submit_;
    DictationStatus             status_;
    Take                        told_;  // What the shortcuts know.
    std::optional<Time>         due_;   // The next step, and its timer.
    Timer                       timer_, correction_;
    Continuation                last_;
    std::string                 last_text_;
    bool                        original_ = false;
    int                         saving_   = 0;
    std::array<Subscription, 4> connections_;
    Alive                       alive_;
};

}  // namespace cex
