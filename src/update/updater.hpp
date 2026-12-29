// Looks for a new version of the app, installs it when the app has no work, and then starts the app again. Main thread only.
//
//     Updater updater(settings, { .idle = [&] { return !dictation.active(); }, .quit = [&] { process.quit(); } });
//     const UpdateLabels l = labels(updater.state());     // For the menu and for the row "Updates" of the General page.
//     updater.press();                                    // The user clicked one of the two.
//     updater.work_ended();                               // A dictation or another job of the app ended. The end of small jobs needs no call.
//     updater.finish();                                   // The last call before the process ends.
//
// The server is a setting of the build: the keys CexUpdateURL, CexUpdateTeam, and CexUpdateChannel in Info.plist. Without a
// URL the updater does nothing, and the menu and the page do not show it. The first check runs 20 seconds after the start.
#pragma once
#include "../base/async.hpp"
#include "../base/signal.hpp"
#include "../store/settings.hpp"
#include "bundle.hpp"

namespace cex {

struct UpdateState {
    enum Phase : uint8_t { off, idle, checking, current, available, downloading, ready, waiting, installing, failed } phase = off;
    std::string version, next, channel, error;  // This version, the new version, "beta", and what went wrong.
};
struct UpdateLabels {
    enum Tone : uint8_t { quiet, accent, danger };
    std::string menu, note, button;  // An empty menu text: no item. An empty button: the item is there, but disabled.
    Tone        tone = quiet;        // Of the note.
};
UpdateLabels labels(const UpdateState & state);

// The app on the disk, and its server.
struct UpdateTarget {
    std::string   bundle, version;  // "/Applications/Cex.app"
    release::Feed feed;
    std::string   opener = "/usr/bin/open";  // Starts the app again. The tests use another program.
    static UpdateTarget this_app();
    // False for a copy that nobody can replace, for example on a disk image, or in the folder where macOS runs a new download.
    [[nodiscard]] bool replaceable() const;
};

class Updater : NoCopy {
  public:
    struct Hooks {
        Fn<bool()> idle;  // The app has no work that a restart would stop.
        Fn<void()> quit;
    };
    Updater(SettingsStore & settings, Hooks hooks, UpdateTarget target = UpdateTarget::this_app());
    ~Updater() { stop_.request_stop(); }

    [[nodiscard]] const UpdateState & state() const { return state_; }
    void                              press();
    void                              work_ended();
    void                              finish();

    Signal<>                    changed;
    Signal<const std::string &> note;  // A message for the user, for example "Update 0.3.0 ready to install".

  private:
    void                                   set(UpdateState::Phase phase);
    void                                   fail(std::string_view message);
    void                                   wait(std::chrono::nanoseconds time);
    Task<std::optional<std::string>>       get(std::string url, uint64_t max_bytes, std::chrono::seconds time);
    Task<std::optional<release::Decision>> ask();
    Task<>                                 check();
    Task<>                                 download();
    Task<>                                 install();

    Hooks                         hooks_;
    UpdateTarget                  target_;
    UpdateState                   state_;
    int                           bucket_ = 0;
    bool                          due_ = false, manual_ = false, open_again_ = false;
    std::optional<release::Stage> stage_;
    Timer                         timer_, look_;
    std::stop_source              stop_;
    Alive                         alive_;
};

// Compares `current` with the version in a file, without a server. A missing file is not an error.
// {"ok":true,"status":"available","current_version":"0.2.0","latest_version":"0.3.0","channel":"beta"}
Result<std::string> check_release_file(const std::string & path, std::string_view current);

// Starts a program after the process `pid` ended, but at most 30 seconds later.
bool run_after(pid_t pid, std::vector<std::string> command);

}  // namespace cex
