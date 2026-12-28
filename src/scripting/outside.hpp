// The two ways out of a script: programs of this Mac and the network. The user must approve the script first; `Engine`
// checks that. Requests and replies are JSON; resources/scripting/host.js makes and reads them.
#pragma once
#include "../base/core.hpp"

namespace cex {

// Work that runs now. The destructor stops it, and then its reply does not arrive.
class Work {
  public:
    explicit Work(Fn<void()> stop) : stop_(std::move(stop)) {}
    Work(Work &&) = default;
    ~Work() {
        if (stop_) stop_();
    }

  private:
    Fn<void()> stop_;
};

// `reply` runs on another thread.
Work run_program(const std::string & request, const std::string & folder, Fn<void(std::string)> reply);
Work fetch(const std::string & request, Fn<void(std::string)> reply);

}  // namespace cex
