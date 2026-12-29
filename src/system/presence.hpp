// Tells if nobody can dictate now: the display sleeps, the screen is locked, another user has the screen, or the Mac sleeps.
// Main thread only.
//
//   Presence presence;
//   changed = presence.changed.connect([&] { if (presence.away()) ... });
#pragma once
#include "../base/signal.hpp"

#include <memory>

namespace cex {

class Presence : NoCopy {
  public:
    Presence();
    ~Presence();
    [[nodiscard]] bool away() const;
    Signal<>           changed;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace cex
