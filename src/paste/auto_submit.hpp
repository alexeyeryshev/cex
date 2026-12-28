// Presses Return after a paste, in the apps and modes for which the user wants it.
//
//     auto_submit.schedule({ .app = target.bundle_id, .released = released, .activity = keys.activity() }, [] { sent });
//
// A Return can send a message, so it must not come by accident. The user has a moment to prevent it: any key, any click,
// and another app stop it. It also needs the proof that the app took the text.
#pragma once
#include "../base/signal.hpp"
#include "paster.hpp"
#include "screen.hpp"

namespace cex {

class AutoSubmit : NoCopy {
  public:
    struct Order {
        std::string       app;           // The bundle id of the app that got the text.
        std::string       page = {};     // If the user wants a Return only on this page: its address, from `Screen::page_url`.
        Clock::time_point released{};    // The time when the user stopped the recording.
        uint64_t          activity = 0;  // The keys and clicks of the user until then, from `KeySource::activity`.
    };
    AutoSubmit(PasteHost & host, const Paster & paster, Screen & screen, Fn<uint64_t()> activity) : host_(host), paster_(paster), screen_(screen), activity_(std::move(activity)) {}

    void schedule(Order order, Fn<void()> sent = {});  // Directly after the paste.
    void cancel();
    [[nodiscard]] bool waits() const { return order_ != nullptr; }

    Signal<> changed;

  private:
    PasteHost &            host_;
    const Paster &         paster_;
    Screen &               screen_;
    Fn<uint64_t()>         activity_;
    std::shared_ptr<Order> order_;
    Subscription           on_front_;

    [[nodiscard]] bool untouched(const Order & o) const { return host_.front_app().bundle_id == o.app && activity_() == o.activity; }
    Task<>             run(std::weak_ptr<Order> order, Fn<void()> sent);
};

}  // namespace cex
