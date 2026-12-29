// The capsule of a meeting: a pill of dark glass in a corner of the screen. It offers to record a call, shows the recording, and tells what became of it.
//
//     Capsule capsule([this](Capsule::Action a) { return act(a); });     // True: the action worked.
//     capsule.prepare([&] { window.redraw(); });                         // The light on the edge. Without it, the edge is a plain line.
//     capsule.show(Capsule::Recording{ .since = start, .title = "Design sync" });
//     capsule.draw(ui);      // In each pass of a view. The capsule stands in a corner of the view, with `kRoom` around it.
//     capsule.hide();        // It goes away as a drop. At the end, `gone()` is true.
//
// The pointer opens the pill of a recording into a card, and a click keeps the card open. The capsule asks for frames only while something moves or
// somebody speaks. The motion and the light are those of an island: see hud/island_body.hpp and hud/glass_rim.hpp. `CapsuleWindow` shows the capsule
// on the screen.
#pragma once
#include <variant>

#include "../hud/glass_rim.hpp"
#include "../hud/island_body.hpp"
#include "../ui/voice_meter.hpp"

namespace cex {

class Capsule : NoCopy {
  public:
    using Time = Clock::time_point;

    struct Recording {
        Time        since;
        std::string title  = {};
        bool        paused = false, muted = false;
        std::string_view warning = {};  // "Microphone is silent". It shows while the recording is not paused and not muted.
        bool        operator==(const Recording &) const = default;
    };
    // The call ended, but the recording runs.
    struct Ended {
        std::optional<Time> stop_at = {};
        bool                operator==(const Ended &) const = default;
    };
    struct Offer {
        std::string title, app;     // "Zoom call detected", and the name for the page with the rules: "Zoom".
        bool        always = true;  // The user can choose "Always record".
        bool        operator==(const Offer &) const = default;
    };
    struct Reminder {
        std::string title, start;  // "Starts in 5m"
        bool        link = false;  // The user can join the call from here.
        bool        operator==(const Reminder &) const = default;
    };
    // The recording ended, and its last parts become text.
    struct Saving {
        bool operator==(const Saving &) const = default;
    };
    // The transcript is ready. This stays for 15 seconds, and the pointer stops the time.
    struct Saved {
        std::string title;
        int64_t     length_ms = 0;
        bool        operator==(const Saved &) const = default;
    };
    using Content = std::variant<Recording, Ended, Offer, Reminder, Saving, Saved>;

    enum class Action : uint8_t { record, dismiss, read_rules, leave_rules, always, never, join, stop, keep, pause, mute, copy_prompt, copy_text, open };

    explicit Capsule(Fn<bool(Action)> act, Fn<Time()> now = Clock::now) : act_(std::move(act)), now_(std::move(now)) { body_.low = kPill, body_.folds = true; }

    void prepare(Fn<void()> ready) { rim_.prepare(std::move(ready)); }  // Until the capsule is gone.
    void show(Content content);
    void hide();
    // The loudness of the user and of the call. True: the capsule rested, and it needs a new frame.
    bool hear(float you, float call);
    void draw(ui::Ui & ui);

    [[nodiscard]] bool     gone() const { return faces_.empty(); }
    [[nodiscard]] bool     moving() const { return moving_; }         // The glass or its content, but not only the voices.
    [[nodiscard]] ui::Size size() const;                              // At the end of the movement.
    [[nodiscard]] ui::Rect pill() const { return pill_; }             // Now, in the view.
    [[nodiscard]] float    alpha() const { return body_.alpha.value; }

    static constexpr struct {
        float left, top, right, bottom;
    } kRoom{ 44, 34, 44, 52 };  // For the shadow of the glass, and for a spring that goes past its end.
    Corner              corner = Corner::top_left;
    bool                still  = false;  // The user wants reduced motion.
    Fn<void(float)>     fade;            // Sets the alpha of the window. Without it, the view fades.
    Fn<void(ui::Point)> drag;            // The user pulls the capsule. The argument is the distance from the start of the press.
    Fn<void()>          drop;

  private:
    static constexpr float kPill = 36;  // The height of a recording.
    struct Button {
        std::string_view    label;
        Action              action;
        ui::glass::Fill     fill;
        std::string_view    symbol = {};
        float               size = 12, gap = 6;  // Of the symbol, and the space to the next button at the left.
        [[nodiscard]] bool  round() const { return !symbol.empty() && fill != ui::glass::Fill::primary; }
        [[nodiscard]] float width() const;
    };
    // One line: a symbol, a text, and buttons.
    struct Line {
        float               start = 46, most = 200;                    // Where the text starts, and how wide the title can be.
        std::string         title = {}, detail = {}, widest = {};      // With the widest detail of a state, the capsule keeps its size.
        std::vector<Button> buttons = {};                              // From the right to the left. Without a button, the text is in the middle.
        ui::Font            large = ui::glass::kBody, small = ui::glass::kLead;
        [[nodiscard]] float title_width() const, detail_width() const, width() const;
    };
    // How much of a part shows, from 0 to 1. It comes a moment after the glass starts to move.
    struct Presence : hud::Glide {
        float wait = kWait;
        bool  step(bool on, bool fades, float dt);  // `fades`: without motion.
        static constexpr float kWait = 0.025f;
    };
    // What the glass shows. The last ones dissolve behind the new one, so each has its own content.
    struct Face {
        Content  content;
        uint64_t id    = 0;
        bool     rules = false;  // The second page of an offer.
        Presence presence = {};
    };

    template <class T> [[nodiscard]] const T * now() const { return faces_.empty() ? nullptr : std::get_if<T>(&faces_.back().content); }
    [[nodiscard]] bool        right() const { return corner == Corner::top_right || corner == Corner::bottom_right; }
    [[nodiscard]] bool        bottom() const { return corner == Corner::bottom_left || corner == Corner::bottom_right; }
    [[nodiscard]] bool        open() const { return now<Recording>() && (pinned_ || (inside_ && armed_)); }
    [[nodiscard]] bool        live() const;  // The capsule shows the voices.
    [[nodiscard]] bool        copied(Action a) const { return (a == Action::copy_text || a == Action::copy_prompt) && now_() < copied_[a == Action::copy_text]; }
    [[nodiscard]] std::string time_of(const Recording & r) const;
    [[nodiscard]] float       head_width(const Recording & r) const;
    [[nodiscard]] Line        line_of(const Face & f) const;
    [[nodiscard]] ui::Rect    place(ui::Ui & ui, ui::Size size) const;
    void                      turn(Content content, bool rules);  // The glass gets another content.
    void                      press(Action a);

    void  step(ui::Ui & ui);
    // One symbol or word becomes another one. From 0 to 1.
    float swap(ui::Ui & ui, bool on, ui::Here here = {}) { return hud::clamp01(hud::glide(ui, on, still ? hud::kFade : hud::kSwap, dt_, here)); }
    ui::glass::Control control(ui::Ui & ui, ui::Rect r, std::string_view label, Action action, const ui::glass::ControlOptions & o);
    void  button(ui::Ui & ui, ui::Rect r, const Button & b);
    void  tool(ui::Ui & ui, ui::Rect r, const std::array<std::string_view, 2> & labels, const std::array<std::string_view, 2> & symbols, Action action, bool on);
    void  row(ui::Ui & ui, ui::Rect r, std::string_view symbol, std::string_view label, Action action);
    void  draw_face(ui::Ui & ui, const Face & f);
    void  draw_line(ui::Ui & ui, const Face & f, const Line & line, ui::Rect r);
    void  draw_head(ui::Ui & ui, const Recording & r);
    void  draw_meter(ui::Canvas & c, ui::Point at, float alpha, float muted) const;
    void  draw_card(ui::Ui & ui, const Recording & r, ui::Rect card, bool live);
    void  draw_grip(ui::Ui & ui);

    Fn<bool(Action)>      act_;
    Fn<Time()>            now_;
    std::vector<Face>     faces_;           // The last one is the content now.
    uint64_t              last_id_ = 0;
    bool                  pinned_ = false, inside_ = false, dragging_ = false;
    bool                  armed_ = true;    // The pointer opens the card. After a click that closes it, the pointer must leave first.
    std::optional<Action> pressed_;         // In this pass.
    std::array<Time, 2>   copied_{};        // Until when the prompt and the transcript show "Copied".
    float                 stay_ = 0;        // Seconds.
    Time                  last_{};

    hud::GlassRim         rim_;
    hud::IslandLight      light_;
    hud::IslandBody       body_;
    Presence              card_;
    ui::Rect              pill_;
    ui::VoiceMeter        you_, call_;
    float                 breath_ = 0;      // Of the light: 1 with a voice. It ends some seconds after the last word.
    bool                  speaks_ = false;  // The bars of the meter move.
    hud::FrameTime        frames_;
    float                 dt_ = 0;          // Zero if this pass does not move anything.
    bool                  moving_ = false, moves_ = false;  // `moves_`: the last frame asked for this one.
    Alive                 alive_;
};

}  // namespace cex
