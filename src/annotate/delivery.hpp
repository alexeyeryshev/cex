// The way of a new annotation to a session of OpenCode. The island shows each step, and its buttons control this class:
//
//     Delivery delivery(router, island);
//     delivery.offer({ .dir = dir, .text = "Move this button", .summary = summary(a, dir), .context = context_of(a.target, home) });
//     delivery.drop();                                       // Another capture needs the island.
//
// If a rule of the user decides, the annotation goes out at once. If not, the user picks a session. Main thread only.
#pragma once
#include "../router/router.hpp"
#include "island.hpp"

namespace cex::annotate {

class Delivery : NoCopy {
  public:
    struct Offer {
        std::string              dir, text, picture, summary;  // Some words and a picture for the island, and the text for the agent.
        router::Context          context;
        std::vector<std::string> apps;                         // The other apps on the screen. The user can make a rule for them.
    };
    Delivery(Router & router, Island & island);
    void offer(Offer offer);
    void drop();

    Signal<const std::string &>   note;          // A text for the user.
    Fn<void(const std::string &)> copy, reveal;  // Text to the clipboard, and a file in the Finder.

  private:
    Task<> look(bool automatic);
    Task<> send(router::Session to, bool remember, std::optional<router::Decision> rule = {});
    Task<> take_back();
    void   ask();
    void   save_rule(size_t scope, size_t target);
    void   remove_rule();
    void   show_saved(std::string detail);
    void   show_sent();

    Router &                     router_;
    Island &                     island_;
    Offer                        offer_;
    std::vector<router::Session> sessions_;
    router::Outcome              sent_;
    Island::Rule                 rule_;      // For the button "Always…".
    uint64_t                     turn_ = 0;  // Each step has its own number, so an answer that comes too late has no effect.
    Alive                        alive_;
};

}  // namespace cex::annotate
