// The glass island under the menu bar during a capture and after it:
//
//     recording -> processing -> saved -> sending -> sent          Each of them can end with an error.
//
//     Island island;
//     island.elapsed = [&] { return now_ms() - start; };
//     island.stop    = [&] { finish(); };
//     island.show({ .show = Island::Show::recording });
//     island.show({ .show = Island::Show::saved, .text = "Move this button", .detail = "OpenCode offline", .picture = sheet });
//
// `saved` opens into the list "Send to", and `sent` opens into the editor of the rule "Always…". A state goes away after some
// seconds, but not while the pointer is on the island. Main thread only. A test draws the island on a `Stage`.
#pragma once
#include "../base/async.hpp"
#include "../hud/curves.hpp"
#include "../router/rules.hpp"
#include "../ui/voice_meter.hpp"
#include "../ui/window.hpp"
#include "ink.hpp"

namespace cex::annotate {

class Island : NoCopy {
  public:
    enum class Show : uint8_t { nothing, recording, processing, saved, sending, sent, error };

    // For the editor: an annotation at `scopes[scope]` goes to `targets[target]`.
    struct Rule {
        std::vector<router::ScopeOption>  scopes;
        std::vector<router::TargetOption> targets;
        size_t                            scope = 0, target = 0;
        bool                              saved = false;
    };
    struct State {
        Show                               show = Show::nothing;
        std::string                        text = {}, detail = {}, picture = {};  // `picture` is a file.
        std::vector<router::Session>       sessions = {};                         // Where `saved` can go. The suggestion is the first one.
        std::string                        suggested = {}, reason = {};           // The id of the suggestion, and why: "Site rule".
        std::optional<router::ScopeOption> place = {};                            // For the switch "Always send from ...".
        std::chrono::milliseconds          undo  = {};                            // How long the user can take a delivery back.
        std::optional<Rule>                rule  = {};                            // For the button "Always…" after a delivery.
    };

    explicit Island(bool windows = true) : windows_(windows) {}
    ~Island();
    void place(const ui::Screen & screen);  // At the start of a capture.
    void show(State state);
    void show_pen(Pen::Mode mode);
    void hear(float rms) { meter_.feed(rms); }
    void draw(ui::Ui & ui);
    [[nodiscard]] Show shown() const { return faces_.empty() || leaves_ ? Show::nothing : faces_.back().state.show; }
    [[nodiscard]] bool contains(ui::Point on_screen) const;

    Fn<int64_t()>                                     elapsed = [] { return 0; };  // The capture time in milliseconds.
    Fn<void()>                                        stop = [] {}, discard = [] {}, copy = [] {}, inspect = [] {}, undo = [] {}, forget = [] {};
    Fn<void()>                                        closed = [] {};  // The user or the time closed the island.
    Fn<void(bool on)>                                 pen = [](bool) {};
    Fn<void(const router::Session &, bool always)>    send = [](const router::Session &, bool) {};
    Fn<void(size_t scope, size_t target)>             remember = [](size_t, size_t) {};  // Saves the rule.

  private:
    // Two states show at the same time while one of them goes away.
    struct Face {
        State      state;
        uint64_t   id    = 0;
        float      width = 0;               // Without the motion.
        hud::Glide wide = {}, presence = {};
        ui::Image  picture     = {};
        bool       has_picture = false;
    };
    // The width of a pill from left to right. The text gives way if the pill becomes too wide.
    struct Parts {
        float lead = 40, text = 0, gap = 18, right = 0;
    };
    [[nodiscard]] Parts measure(const Face & f) const;
    [[nodiscard]] float sheet_height(const State & s) const;
    [[nodiscard]] float room() const { return screen_.visible.w > 0 ? screen_.visible.w - 24 : 1e6f; }
    [[nodiscard]] bool  can_open(const State & s) const { return s.show == Show::saved ? !s.sessions.empty() : s.show == Show::sent && s.rule; }
    void open(bool on);
    void close();
    void leave();
    void keep_time(ui::Ui & ui);
    void fit_window();
    bool watch(const ui::Event & e);
    void drag(ui::Ui & ui);
    Task<> load_picture(uint64_t id, std::string path);

    void dissolve(ui::Ui & ui, ui::Rect r, ui::Point middle, float presence, float scale, const Fn<void()> & body);
    void part(ui::Ui & ui, ui::Rect r, bool on, const Fn<void()> & body, ui::Here here = {});
    void draw_face(ui::Ui & ui, Face & f, ui::Rect pill, bool now);
    void draw_recording(ui::Ui & ui, ui::Rect bar);
    void draw_pen(ui::Ui & ui, ui::Rect r);
    void draw_message(ui::Ui & ui, const Face & f, ui::Rect bar);
    void draw_badge(ui::Ui & ui, const Face & f, ui::Point center);
    void draw_undo(ui::Ui & ui, ui::Rect r);
    void draw_saved(ui::Ui & ui, const Face & f, ui::Rect bar, float height);
    void draw_send(ui::Ui & ui, const State & s, ui::Rect r);
    void draw_list(ui::Ui & ui, const State & s, ui::Rect sheet);
    void draw_editor(ui::Ui & ui, const State & s, ui::Rect sheet);
    [[nodiscard]] std::vector<const router::Session *> found(const State & s) const;

    bool                        windows_, still_ = false;  // `still_`: the user does not want motion.
    std::unique_ptr<ui::Window> window_;
    Subscription                user_;
    Timer                       gone_;
    ui::Screen                  screen_;
    ui::Rect                    frame_, pill_;             // Of the window on the screen, and of the glass in the window.
    std::optional<ui::Point>    grab_;                     // The user drags the island.
    enum class Press : uint8_t { none, inside, outside } press_ = Press::none;

    std::vector<Face>           faces_;                    // The last one is the state now.
    uint64_t                    last_id_ = 0;
    bool                        leaves_ = false;
    Fn<void()>                  then_;                     // What a click does, after the view is complete.
    Pen::Mode                   pen_;
    ui::VoiceMeter              meter_;

    // The time of the view, in seconds.
    std::optional<double>       since_;                    // The state shows, or the pointer left.
    double                      now_ = 0, life_ = 0, undo_ = 0, grace_ = 0, copied_ = 0, metered_ = 0;
    bool                        holds_ = false, held_ = false, asks_ = false;  // The pointer keeps the state. "Discard" or "Keep".

    bool                        open_ = false;             // The list, or the editor.
    std::string                 query_;
    int                         selected_ = 0, top_ = 0;   // Of the list: the selected row, and the first visible one.
    float                       wheel_ = 0;
    bool                        always_ = false;
    size_t                      scope_ = 0, target_ = 0;   // Of the editor.
    std::vector<ui::Image>      icons_;
    Alive                       alive_;
};

}  // namespace cex::annotate
