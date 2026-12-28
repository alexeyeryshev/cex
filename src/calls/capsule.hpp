// The capsule: a small pill in a corner of the screen. It offers to record a call, shows the recording with its wave, and
// tells what became of it.
//
//     Capsule capsule([this](Capsule::Action a) { return act(a); });     // True: the action worked.
//     capsule.show(Capsule::Recording{ .since = start });
//     capsule.draw(ui);      // In each pass of a view. The pill stands in a corner of the view, and its shadow has `kRoom`.
//     capsule.hide();        // It fades out. At the end, `gone()` is true.
//
// The capsule asks for frames only while something moves. `CapsuleWindow` shows it on the screen.
#pragma once
#include <variant>

#include "../base/async.hpp"
#include "glyphs.hpp"
#include "wave.hpp"

namespace cex {

class Capsule : NoCopy {
  public:
    using Time = Clock::time_point;

    struct Recording {
        Time since;
        bool paused = false, muted = false;
        bool operator==(const Recording &) const = default;
    };
    // The call ended, but the recording runs.
    struct Ended {
        std::string         call;
        std::optional<Time> stop_at{};
        bool                operator==(const Ended &) const = default;
    };
    struct Offer {
        std::string title, app;    // "Zoom call detected", and the name for the page with the rules: "Zoom".
        std::string key;           // The app, or the host of the page. For the icon.
        bool        page   = false;
        bool        always = true;  // The user can choose "Always record".
        bool        operator==(const Offer &) const = default;
    };
    struct Reminder {
        std::string title, start;  // "Starts in 5m"
        bool        link = false;  // The user can join the call from here.
        bool        operator==(const Reminder &) const = default;
    };
    // The transcript is ready. This stays for 15 seconds, and the pointer stops the time.
    struct Saved {
        std::string title;
        int64_t     length_ms = 0;
        bool        operator==(const Saved &) const = default;
    };
    using Content = std::variant<Recording, Ended, Offer, Reminder, Saved>;

    enum class Action : uint8_t { record, dismiss, read_rules, leave_rules, always, never, join, stop, keep, pause, mute, copy_prompt, copy_text, open };

    explicit Capsule(Fn<bool(Action)> act, Fn<Time()> now = Clock::now) : act_(std::move(act)), now_(std::move(now)) {}

    void show(Content content);
    void hide() { on_ = dragging_ = false; }
    // The loudness of the recording now. True: the wave rested, and it needs a new frame.
    bool hear(float level);
    void draw(ui::Ui & ui);

    [[nodiscard]] bool     gone() const { return !on_ && presence_.value == 0; }
    [[nodiscard]] bool     moving() const { return moving_; }
    [[nodiscard]] ui::Size size() const;                                        // At the end of the movement.
    [[nodiscard]] ui::Size size_now() const { return { w_.value, h_.value }; }

    static constexpr struct {
        float left, top, right, bottom;
    } kRoom{ 22, 18, 22, 28 };
    Corner                corner = Corner::top_left;
    bool                  still  = false;  // The user wants reduced motion.
    Fn<void(ui::Point)>   drag;            // The user pulls the pill. The argument is the distance from the start of the press.
    Fn<void()>            drop;

  private:
    enum class Style : uint8_t { neutral, contrast, submit, more, close };
    struct Button {
        std::string_view label;
        Action           action;
        Style            style = Style::neutral;
        [[nodiscard]] float width(bool small) const;
    };
    // A line of text with buttons.
    struct Banner {
        float               width = 0, text = 0;  // `text` is the place of the title.
        std::string         title, detail;
        std::vector<Button> buttons;  // From the right to the left.
        bool                small = false;
    };
    struct Row {
        std::string_view label;
        Action           action;
        Glyph            glyph;
        bool             lead = false, done = false, warning = false, filled = false;
    };
    // What the parts need in one pass.
    struct Frame {
        ui::Ui &  ui;
        ui::Theme theme;
        ui::Color body;
        ui::Rect  pill, full;  // Now, and at the end of the movement.
    };

    [[nodiscard]] bool     right() const { return corner == Corner::top_right || corner == Corner::bottom_right; }
    [[nodiscard]] bool     bottom() const { return corner == Corner::bottom_left || corner == Corner::bottom_right; }
    [[nodiscard]] bool     open() const { return std::holds_alternative<Recording>(content_) && (pinned_ || (inside_ && armed_)); }
    [[nodiscard]] bool     copied(Action a) const { return now_() < copied_[a == Action::copy_text]; }
    [[nodiscard]] std::string time_of(const Recording & r) const;
    [[nodiscard]] ui::Rect place(ui::Ui & ui, ui::Size size) const;
    [[nodiscard]] ui::Rect plate(const ui::Rect & pill, const Recording & r) const;  // Of the wave.
    [[nodiscard]] Banner   banner(bool rules) const;
    void                   step(ui::Ui & ui);
    void                   press(Action a);

    ui::Touch touch(ui::Ui & ui, ui::Rect r, std::string_view label, Action action);
    void      button(const Frame & f, ui::Rect r, const Button & b, bool small);
    void      row(const Frame & f, ui::Rect r, const Row & row, float alpha = 1);
    void      draw(const Frame & f, const Recording & r);
    void      draw(const Frame & f, const Ended & e);
    void      draw(const Frame & f, const Offer & o);
    void      draw(const Frame & f, const Reminder & r);
    void      draw(const Frame & f, const Saved & s);
    void      draw(const Frame & f, const Banner & b);

    Fn<bool(Action)>      act_;
    Fn<Time()>            now_;
    Content               content_;
    bool                  on_ = false, moving_ = false, waves_ = false;
    bool                  rules_ = false, pinned_ = false, inside_ = false, dragging_ = false;
    bool                  armed_ = true;  // The pointer opens the capsule. After a click that closes it, the pointer must leave first.
    bool                  over_button_ = false;
    std::optional<Action> pressed_;       // In this pass.
    std::array<Time, 2>   copied_{};
    float                 stay_ = 0;      // Seconds.
    float                 level_ = 0;
    int64_t               second_ = 0;    // The time that shows.
    Time                  last_{};
    double                drawn_ = 0;
    hud::Glide            presence_, w_, h_, rows_, page_;
    DotWave               wave_;
    std::string           icon_key_;
    ui::Image             icon_;
    Alive                 alive_;
};

}  // namespace cex
