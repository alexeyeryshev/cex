// The stack of new captures in a corner of the screen. The user opens, copies, drags, pins, or deletes a capture there.
//
//     stack.action = [&](ThumbnailAction a, const Thumbnail & capture) { ... };
//     stack.push({ path, CaptureKind::screenshot });
//
// Each card is a small window of its own, so the area between the cards belongs to the app behind them.
#pragma once
#include "../ui/window.hpp"
#include "preview.hpp"

namespace cex {

struct Thumbnail {
    std::string path;
    CaptureKind kind = CaptureKind::screenshot;
};
enum class ThumbnailAction : uint8_t { open, copy, pin, trash, reveal, dismiss };

// One card, without its window.
class ThumbnailCard : NoCopy {
  public:
    static constexpr ui::Size size{ 204, 144 };
    // The picture, and two blurred copies: `cover` fills the card behind a picture with another shape, and `soft` is under
    // the buttons.
    struct Look {
        CapturePreview preview;
        ui::Image      cover, soft;
    };
    static Look make_look(CapturePreview p);  // For any thread.

    explicit ThumbnailCard(Thumbnail t) : capture(std::move(t)) {}
    void draw(ui::Ui & ui);
    [[nodiscard]] bool idle() const { return idle_; }  // The user does nothing with this card.

    const Thumbnail           capture;
    Look                      look;
    Fn<void(ThumbnailAction)> action;

  private:
    void act(ThumbnailAction a);
    void menu(ui::Ui & ui, ui::Point at, bool full);
    void badge(ui::Canvas & c, float alpha) const;
    void buttons(ui::Ui & ui, bool copied);

    bool   menu_ = false, drags_ = false, copies_ = false, idle_ = true;
    double copied_until_ = 0;
    Alive  alive_;
};

// The place of a card, where 0 is the newest one, and the number of cards that fit.
ui::Rect thumbnail_frame(ui::Rect visible, Corner corner, size_t index);
size_t   thumbnail_room(ui::Rect visible);

class ThumbnailStack : NoCopy {
  public:
    explicit ThumbnailStack(SettingsStore & settings, bool windows = true);
    ~ThumbnailStack();
    void push(Thumbnail capture);           // A capture that is already there moves to the front.
    void remove(const std::string & path);  // With an animation.
    [[nodiscard]] std::vector<std::string> paths() const;  // Newest first. For tests.

    Fn<void(ThumbnailAction, const Thumbnail & capture)> action;

  private:
    struct Item;
    static Task<> load(std::weak_ptr<Item> to, Thumbnail capture);
    void          arrange(std::chrono::milliseconds animation);
    void          close_later(Item & item);

    SettingsStore &                    settings_;
    bool                               windows_;
    ui::Rect                           visible_;  // Of the screen with the stack.
    std::vector<std::shared_ptr<Item>> items_;    // Newest first.
    Subscription                       changed_;
    Alive                              alive_;
};

}  // namespace cex
