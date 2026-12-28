// Plays a recording from its start. Main thread only.
//
//     if (player.play(path)) show_stop_button();
#pragma once
#include "../base/signal.hpp"

namespace cex {

class Player : NoCopy {
  public:
    Player();
    ~Player();
    Result<>           play(const std::string & path);  // Stops the recording before.
    void               stop();
    [[nodiscard]] bool playing() const;

    Signal<> changed;  // Started or ended.

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace cex
