// The card on the Captures page that sends an annotation: the user picks a session of OpenCode.
//
//     RouterPicker picker(router);
//     picker.open(capture.path, context);
//     picker.draw(column);                   // In the view of the page. Draws nothing while the card is closed.
//     s = picker.note.connect([&](const std::string & text) { page.show(text); });
#pragma once
#include "../ui/page.hpp"
#include "router.hpp"

namespace cex {

namespace router {
// The suggestion first, then the newest. Each session once.
std::vector<Session> rank_sessions(std::vector<Session> sessions, std::string_view suggested, size_t max);
}  // namespace router

class RouterPicker : NoCopy {
  public:
    explicit RouterPicker(Router & router) : router_(router) {}

    void open(std::string dir, router::Context context);
    void close();
    [[nodiscard]] bool active() const { return !dir_.empty(); }
    void draw(ui::Column & page);

    Signal<>                    changed;  // Draw the page again.
    Signal<const std::string &> note;     // A short text for the user. Empty: nothing to say.

  private:
    Task<> refresh();
    Task<> send(router::Session session);
    void   skip();
    void   say(const std::string & text) { note(text), changed(); }
    [[nodiscard]] std::string scope() const;

    Router &                     router_;
    std::string                  dir_;  // The annotation. Empty: the card is closed.
    router::Context              context_;
    std::vector<router::Session> sessions_;
    std::string                  suggested_;
    bool                         remember_ = false;
    Alive                        alive_;
};

}  // namespace cex
