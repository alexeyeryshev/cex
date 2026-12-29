// How the first-run guide moves on: its pages, what it waits for, and what it asks from the app.
//
//     setup or models → demo → microphone → accessibility → waiting (for the model) → practice → ready
//
// After the demo, the guide stops only for the things that are not done yet. `Flow` has no windows and asks macOS nothing: it reads the `World`,
// its time comes from `step`, and it asks for changes with the `Requests`.
#pragma once
#include "../base/fields.hpp"
#include "../models/models.hpp"
#include "../system/permissions.hpp"
#include "practice.hpp"
#include "scene.hpp"

namespace cex::guide {

enum class Page : uint8_t { setup, models, demo, microphone, accessibility, waiting, sketch, practice, ready };

// What stays between two starts of the app.
struct Progress {
    std::optional<Page> step;
    bool                done = false;
    int                 best = 0;  // The most messages that burned in one practice.
};
// The page for the start of the app. A user who finished the guide, or who used the app before it, does not see it.
std::optional<Page> opens_at(const Progress & p, bool first_launch);

// A speech model that the user can choose: an offer, or another model on this Mac.
struct Choice {
    std::string id, name, path;  // Without `id` it is no offer. Without `path` it is not on this Mac.
    uint64_t    bytes = 0;
    bool        multilingual = false;
    [[nodiscard]] const std::string & key() const { return id.empty() ? path : id; }
};
struct World {
    Access                  microphone = Access::unknown, accessibility = Access::unknown;
    ControlList             control;            // Where the user allows the app to paste.
    bool                    in_front   = true;  // The guide has the keyboard. If not, the System Settings can have it.
    std::vector<Choice>     choices;            // The recommended one is the first.
    std::string             in_use;             // The path of the model of the settings.
    Binding                 shortcut            = Binding::dictation();
    enum class Engine : uint8_t { loading, ready, failed } engine = Engine::loading;
    std::optional<Download> download;
    bool                    starts_at_login = false;
    bool                    grail           = true;  // The icon in the menu bar is the grail, and not the hexagon.
};
struct Requests {
    Fn<void(const std::string & id)>   download;
    Fn<void()>                         stop_download;
    Fn<void(const std::string & path)> use_model;    // Loads a model that is on this Mac.
    Fn<void()>                         choose_file;  // Asks the user for a model file, and calls `Flow::use_file`.
    Fn<void(Permission)>               allow;
    Fn<void()>                         allow_again;  // Deletes the old answer for accessibility before the question.
    Fn<void()>                         toggle_login, use_tap;
    Fn<void(const Progress &)>         save;
    Fn<void(bool settings)>            leave;        // The guide is over. The window closes, or the settings open.
};

// The timetable of the demo: a reply by hand that goes wrong, and then the same reply with the voice.
struct Play {
    Play();
    static constexpr std::string_view kReply = "Yes, we're ready. Everything's tested, go ahead.";
    static constexpr float            kHeld  = 1.5f;  // The user holds the shortcut for this time.
    struct Word {
        std::string_view text;
        float            right;  // The end of the word in the field.
        Flight           flight;
    };
    Scene             scene{ launch_script(), 0.8f };
    float             typing, voice, take, send, ends;  // The first key, the end of the keyboard, the shortcut goes down, the reply goes out, the end.
    std::vector<Word> words;
};

class Flow : NoCopy {
  public:
    explicit Flow(Requests requests) : ask_(std::move(requests)) {}

    World    world;
    Progress progress;
    bool     still = false;  // The user reduced the motion: things fade in their place.
    uint64_t seed  = 0;      // The order of the messages in the practice.

    // Opens the guide, one time for each object. `again` means that the user asked for it, so the model in use stays.
    void open(Page at, bool again);
    // Before each frame, and after each change of the world. `now` is in seconds.
    void step(double now);

    // --- The buttons ---
    void next();
    void skip();
    void back();  // To the list of models.
    void pick(const Choice & c);
    void use_file(const std::string & path);
    void retry();  // Downloads or loads the model again.
    void choose_file() { ask_.choose_file(); }
    void watch_another();
    void allow(Permission p);
    void allow_again();
    void toggle_login();
    void use_tap();
    void finish_practice();
    void try_again() { turn(Page::practice); }
    void leave(bool settings);

    // --- What the pages show ---
    [[nodiscard]] bool   active() const { return active_; }
    [[nodiscard]] Page   page() const { return page_; }
    [[nodiscard]] Page   last_page() const { return last_; }
    [[nodiscard]] float  clock() const { return clock_; }
    [[nodiscard]] float  now() const { return clock_ - opened_; }  // Seconds since the page opened.
    [[nodiscard]] float  last_now() const { return clock_ - last_opened_; }
    static constexpr float kLeaving = 0.4f;
    [[nodiscard]] bool   leaving() const { return last_ != page_ && now() < kLeaving; }
    [[nodiscard]] bool   moves() const;  // The page needs a frame now. Without it, nothing moves.

    [[nodiscard]] const Choice & chosen() const;
    [[nodiscard]] bool           picked() const { return picked_; }  // The user, or the guide itself, decided for this model.
    [[nodiscard]] bool           installed() const { return !chosen().path.empty(); }
    [[nodiscard]] bool           model_here() const { return installed() && world.engine != World::Engine::failed; }
    [[nodiscard]] bool           model_failed() const;
    [[nodiscard]] const Download * downloading() const;  // The chosen model comes now.
    [[nodiscard]] bool           stalled() const { return stalled_; }
    [[nodiscard]] float          seconds_left() const;   // 0 if nobody knows.
    [[nodiscard]] bool           had_model() const { return had_model_; }  // The model was here before the guide.
    [[nodiscard]] bool           listed() const { return listed_; }        // The user chose from the list, so there is a way back to it.
    [[nodiscard]] bool           granted() const { return world.microphone == Access::granted && world.accessibility == Access::granted; }
    [[nodiscard]] bool           accessibility_asked() const { return asked_; }
    [[nodiscard]] bool           accessibility_stale() const { return stale_; }  // An older entry can keep it off.
    [[nodiscard]] float          since_grant() const { return clock_ - granted_at_; }
    static constexpr float       kGrantRests = 0.6f, kFloatsOff = 0.7f;  // The check mark stays for a moment, and then the card flies away.
    [[nodiscard]] float          since_login() const { return clock_ - login_at_; }
    static constexpr float       kLoginBurst = 0.6f;
    [[nodiscard]] float          model_since() const { return clock_ - here_at_; }

    std::optional<Play>     play;    // On the page `demo`.
    std::optional<Practice> practice;  // On the page `practice`, and while it leaves.
    std::optional<Scene>    sketch;  // On the page `sketch`.
    [[nodiscard]] float     sketch_time() const { return clock_ - sketch_from_; }
    [[nodiscard]] bool      more_sketches() const { return sketches_ < kWaitingScripts; }

  private:
    void               turn(Page to);
    [[nodiscard]] Page needs() const;  // The first thing that is not done.
    void               advance();
    void               ask_accessibility();
    void               follow_download(double now);
    void               follow_accessibility(double now);
    void               save();

    Requests ask_;
    bool     active_ = false, fresh_ = false;
    Page     page_ = Page::setup, last_ = Page::setup;
    double   seen_ = 0;
    float    clock_ = 0, opened_ = -100, last_opened_ = -100;

    std::string chosen_;                // The key of a choice.
    Choice      file_;                  // A file that the user chose. It can be no model, and then it is not in the list.
    std::string staged_;                // The model that the guide asked to load.
    bool        picked_ = false, listed_ = false, had_model_ = false, practised_ = false;
    std::vector<std::pair<double, uint64_t>> pace_;  // The bytes of the download in the last seconds.
    bool        stalled_ = false;
    float       here_at_ = kNever, granted_at_ = kNever, login_at_ = -100;

    bool   asked_ = false, stale_ = false, left_ = false;  // Accessibility. `left_`: another app was in front since the question.
    double asked_at_ = 0, back_at_ = 0;

    int   sketches_ = 0;
    float sketch_from_ = 0, sketch_seen_ = 0;
};

}  // namespace cex::guide

namespace cex {
template <> inline constexpr auto kNames<guide::Page> = names<guide::Page>({
    { guide::Page::setup, "welcome" },         { guide::Page::models, "welcome" },      { guide::Page::demo, "demo" },          { guide::Page::microphone, "microphone" },
    { guide::Page::microphone, "mic" },        { guide::Page::accessibility, "accessibility" }, { guide::Page::accessibility, "ax" }, { guide::Page::waiting, "model_wait" },
    { guide::Page::waiting, "download" },      { guide::Page::sketch, "model_wait" },   { guide::Page::practice, "try_it" },    { guide::Page::practice, "try" },
    { guide::Page::ready, "ready" },
});
template <> inline constexpr auto kFields<guide::Progress> = std::tuple{ Field{ "step", &guide::Progress::step }, Field{ "done", &guide::Progress::done }, Field{ "best", &guide::Progress::best } };
}  // namespace cex
