// The first-run guide in a window of its own: a demo, the speech model, the permissions, a practice with a score, and the last page.
//
//     Onboarding guide(settings, models, permissions, { .speech = [&] { return speech.state(); }, .load_model = ... });
//     if (!guide.start(first_launch)) window.open();     // True: the guide shows, because the user did not complete it.
//     auto a = guide.closed.connect([&](bool settings) { if (settings) window.open(); });
//     auto b = dictation.changed.connect([&](const DictationStatus & s) { guide.show(s); });  // Also `level` and `end`.
//     dictation.take_text = [&](const std::string & text) { return guide.take_text(text); };
//
// The guide keeps its page and the best score in a small file, so it goes on at the same page after the user closed it. Without an open window,
// nothing else of it is in memory. flow.hpp has the steps, and guide.hpp has the pages. Main thread only.
#pragma once
#include "../asr/speech.hpp"
#include "../base/paths.hpp"
#include "../dictation/dictation.hpp"
#include "../models/models.hpp"
#include "../system/apps.hpp"
#include "../system/permissions.hpp"

#include <functional>

namespace cex {
namespace guide {
enum class Hearing : uint8_t;
enum class Page : uint8_t;
struct Progress;
struct Requests;
}  // namespace guide
namespace ui {
class Ui;
}

class Onboarding : NoCopy {
  public:
    // What the guide needs from other modules.
    struct Hooks {
        std::function<Speech::State()> speech              = [] { return Speech::State::empty; };  // `failed` also while an older model still works.
        std::function<void()>          load_model          = [] {};                                // Again, after a failure.
        std::function<bool()>          starts_at_login     = cex::starts_at_login;
        std::function<Result<>(bool)>  set_starts_at_login = cex::set_starts_at_login;  // The guide calls it on another thread.
        std::function<std::vector<std::string>(const FilePanel &)> choose_files = cex::choose_files;
        bool                           window              = true;                      // A test has no window. It puts `view` on a stage.
    };
    Onboarding(SettingsStore & settings, Models & models, Permissions & permissions, Hooks hooks, std::string file = data_path("onboarding.json"));
    ~Onboarding();

    // Opens the guide if the user did not complete it, or brings its window to the front. Returns true if it is open.
    bool               start(bool first_launch);
    // The user asks for the guide: from its start, or from the last page. Returns the name of the page that shows now.
    std::string_view   open(bool reset);
    void               close(bool settings = false);  // The guide opens at the same page the next time. `settings`: the user wants to see them.
    [[nodiscard]] bool is_open() const { return open_ != nullptr; }
    void               refresh();  // The state of the speech engine changed.

    Signal<>     opened;  // The window shows next. The app needs its Dock icon now.
    Signal<bool> closed;  // With the argument of `close`.

    // The practice listens to the dictations.
    void show(const DictationStatus & status);
    void level(const AudioBlock & block) { level_ = block.rms; }
    void end(const DictationResult & result);
    bool take_text(const std::string & text);  // For `Dictation::take_text`: true if the text is an answer in the practice.

    void view(ui::Ui & ui);

  private:
    struct Open;

    [[nodiscard]] guide::Progress saved() const;
    [[nodiscard]] guide::Requests requests();
    void begin(guide::Page page, bool again);
    void choose_file();
    void toggle_login();
    bool observe(guide::Hearing what, std::string_view text = {});  // False if the practice does not run.

    SettingsStore &       settings_;
    Models &              models_;
    Permissions &         permissions_;
    Hooks                 hooks_;
    std::string           file_;
    float                 level_ = 0;  // The loudness of the microphone.
    std::unique_ptr<Open> open_;
    Alive                 alive_;
};

}  // namespace cex
