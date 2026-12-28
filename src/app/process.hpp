// The app as macOS sees it: the Dock icon, the menus, and the requests to open or to quit.
#pragma once
#include "../base/signal.hpp"

namespace cex {

class Process : NoCopy {
  public:
    Process();
    ~Process();
    [[noreturn]] void run();

    // An app with a Dock icon has menus, and its windows come to the front. The app starts without the icon.
    void               set_dock_icon(bool visible);
    [[nodiscard]] bool dock_icon() const;

    Signal<> reopened;  // The user opened the app again, or clicked the Dock icon.
    Signal<> quitting;  // macOS or the user asks to quit. Save the work, and then call `finish`.
    void     quit();    // The app itself asks to quit.
    // Ends the process without destructors: the kernel frees the memory faster, and a loaded model stays in one piece.
    [[noreturn]] static void finish();

    // Saves a picture of the main window. For tests of the full app.
    static Result<> save_window(const std::string & path);

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace cex
