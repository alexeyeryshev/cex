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
//
// The glass springs to the size of each state, and the content dissolves into the next content. The light on the edge tells what the island does:
// it listens, it works, or it sent something. See hud/island_body.hpp and hud/glass_rim.hpp.
#pragma once
#include "../base/async.hpp"
#include "../hud/glass_rim.hpp"
#include "../hud/island_body.hpp"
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
    void place(const ui::Screen & screen);  // At the start of a capture. The light of the edge needs some time to be ready.
    void show(State state);
    void show_pen(Pen::Mode mode);
    void hear(float rms) {
        if (!faces_.empty()) faces_.back().meter.feed(rms);
    }
    void draw(ui::Ui & ui);
    [[nodiscard]] Show shown() const { return faces_.empty() || body_.leaves() ? Show::nothing : faces_.back().state.show; }
    [[nodiscard]] bool contains(ui::Point on_screen) const;

    // The glass now, in the view.
    struct Shape {
        ui::Rect rect;
        float    radius = 0, alpha = 0;
    };
    [[nodiscard]] Shape shape() const { return { pill_, body_.radius(), body_.alpha.value }; }

    Fn<int64_t()>                                     elapsed = [] { return 0; };  // The capture time in milliseconds.
    Fn<void()>                                        stop = [] {}, discard = [] {}, copy = [] {}, inspect = [] {}, undo = [] {}, forget = [] {};
    Fn<void()>                                        closed = [] {};  // The user or the time closed the island.
    Fn<void(bool on)>                                 pen = [](bool) {};
    Fn<void(const router::Session &, bool always)>    send = [](const router::Session &, bool) {};
    Fn<void(size_t scope, size_t target)>             remember = [](size_t, size_t) {};  // Saves the rule.

  private:
    // The open part under the pill: the list, or the editor. While it folds, it keeps its size and its content.
    struct Sheet {
        bool        open = false;
        float       width = 0, tall = 0;
        hud::Glide  presence;
        std::string query;                   // Of the list, with the selected row and the first visible row.
        int         selected = 0, top = 0;
        float       wheel  = 0;
        bool        always = false;
        size_t      scope = 0, target = 0;   // Of the editor.
    };
    // All that one state shows. The old states dissolve behind the new one, so each one has its own copy, and nothing changes in it anymore.
    struct Face {
        State                  state;
        uint64_t               id = 0;
        hud::Glide             width, presence, badge;
        Sheet                  sheet;
        std::string            time;         // Of the recording.
        ui::VoiceMeter         meter;
        Pen::Mode              pen;
        bool                   asks = false;  // "Discard" or "Keep".
        double                 undo = 0, grace = 25, copied = 0;  // Seconds. `grace` is more time for an undo while the pointer is here.
        ui::Image              picture;
        bool                   has_picture = false;
        std::vector<ui::Image> icons;        // Of the rule.
    };
    // The width of a pill from left to right. The text gives way if the pill becomes too wide.
    struct Parts {
        float               lead = 40, text = 0, gap = 18, right = 0;
        [[nodiscard]] float width() const { return 2 * std::ceil((lead + text + gap + right) / 2 - 0.001f); }  // The middle is on a whole point, so all is sharp.
    };
    [[nodiscard]] Parts     measure(const Face & f) const;
    [[nodiscard]] float     sheet_height(const Face & f) const;
    [[nodiscard]] ui::Size  size_of(const Face & f) const;  // Without the motion.
    [[nodiscard]] float     room() const { return area_.w > 0 ? area_.w - 24 : 1e6f; }
    [[nodiscard]] bool      can_open(const State & s) const { return s.show == Show::saved ? !s.sessions.empty() : s.show == Show::sent && s.rule; }
    [[nodiscard]] bool      spins(const State & s) const;   // The light cannot tell that the island works.
    void                    open(bool on);
    void                    close();
    void                    leave();
    void                    finish();  // After the motion.
    Task<>                  load(uint64_t id, std::string picture, std::vector<router::ScopeOption> scopes);

    void                    keep_time(ui::Ui & ui);
    void                    move(ui::Ui & ui);
    [[nodiscard]] ui::Point goal(ui::Size size) const;
    void                    follow();
    void                    aim(ui::Point on_screen);
    bool                    watch(const ui::Event & e);
    void                    drag(ui::Ui & ui);

    // A length that springs together with the walls.
    float wall(ui::Ui & ui, float to, ui::Here here = {}) { return hud::glide(ui, to, hud::kWalls, still_ ? 1e6f * dt_ : dt_, here); }
    void  part(ui::Ui & ui, ui::Rect r, bool on, const Fn<void(ui::Rect)> & body, ui::Here here = {});
    void  draw_face(ui::Ui & ui, Face & f);
    void  draw_sheet(ui::Ui & ui, Face & f, bool now);
    void  draw_recording(ui::Ui & ui, Face & f, ui::Rect bar);
    void  draw_pen(ui::Ui & ui, const Pen::Mode & mode, ui::Rect r, ui::Rect reach);
    void  draw_message(ui::Ui & ui, Face & f, ui::Rect bar);
    void  draw_badge(ui::Ui & ui, const Face & f, ui::Point center);
    void  draw_undo(ui::Ui & ui, const Face & f, ui::Rect r);
    void  draw_always(ui::Ui & ui, const Face & f, ui::Rect r);
    void  draw_saved(ui::Ui & ui, Face & f, ui::Rect bar);
    void  draw_picture(ui::Ui & ui, const Face & f, ui::Rect bar);
    void  draw_send(ui::Ui & ui, const Face & f, ui::Rect r);
    void  draw_list(ui::Ui & ui, Face & f, ui::Rect sheet);
    void  draw_editor(ui::Ui & ui, Face & f, ui::Rect sheet);
    [[nodiscard]] static std::vector<const router::Session *> found(const Face & f);
    [[nodiscard]] static std::vector<ui::Image>               icons_of(std::span<const router::ScopeOption> scopes);  // For another thread.

    bool                        windows_, still_ = false;  // `still_`: the user does not want motion.
    std::unique_ptr<ui::Window> window_;
    Subscription                user_;
    Timer                       gone_;
    ui::Rect                    area_, frame_, pill_;      // Where the island can be on the screen, the window there, and the glass in the window.
    uint32_t                    screen_ = 0;
    float                       tall_ = 0;                 // Of the window.
    ui::Point                   home_;                     // On the screen, the middle of the top edge. The user can drag it.
    hud::Glide                  x_, y_;                    // The same, now: an open sheet can need another place.
    std::optional<ui::Point>    grab_;                     // The pointer drags the island here.
    enum class Press : uint8_t { none, inside, outside } press_ = Press::none;
    bool                        deaf_ = true;              // The window ignores the pointer.

    hud::GlassRim               rim_;
    hud::IslandLight            light_;
    hud::IslandBody             body_;
    std::vector<Face>           faces_;                    // The last one is the state now.
    uint64_t                    last_id_ = 0;
    Pen::Mode                   pen_;
    Fn<void()>                  then_;                     // What a click does, after the view is complete.

    // The time of the view, in seconds.
    hud::FrameTime              frames_;
    float                       dt_ = 0;                   // Zero if this pass does not move anything.
    bool                        moves_ = false;            // The last frame asked for this one.
    bool                        live_ = false;             // The state that the view draws now takes clicks.
    std::optional<double>       since_;                    // The state shows, or the pointer left.
    double                      now_ = 0, life_ = 0;
    bool                        holds_ = false, held_ = false;  // The pointer keeps the state.
    Alive                       alive_;
};

}  // namespace cex::annotate
