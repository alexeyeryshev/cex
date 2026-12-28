// Tells other modules that something changed. Main thread only.
//
//   Signal<int> level;
//   Subscription s = level.connect([](int v) { ... });   // Ends when `s` is destroyed.
//   level(5);
#pragma once
#include "core.hpp"

#include <algorithm>

namespace cex {

class Subscription {
  public:
    Subscription() = default;
    explicit Subscription(std::shared_ptr<void> slot) : slot_(std::move(slot)) {}
    void stop() { slot_.reset(); }

  private:
    std::shared_ptr<void> slot_;
};

template <class... A> class Signal : NoCopy {
  public:
    [[nodiscard]] Subscription connect(Fn<void(A...)> f) {
        auto slot = std::make_shared<Fn<void(A...)>>(std::move(f));
        slots_.push_back(slot);
        return Subscription(std::move(slot));
    }
    // A slot may connect or disconnect slots while this runs. A new slot gets the next signal.
    void operator()(A... a) {
        const auto now = slots_;
        for (const auto & weak : now)
            if (const auto slot = weak.lock()) (*slot)(a...);
        std::erase_if(slots_, [](const auto & weak) { return weak.expired(); });
    }

  private:
    std::vector<std::weak_ptr<Fn<void(A...)>>> slots_;
};

}  // namespace cex
