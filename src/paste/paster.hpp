// Puts a text into the app in front with ⌘V, and then gives the user the old clipboard back.
//
//     Paster paster(*host);
//     paster.remember();                      // When a dictation starts and when it stops, so the paste has less to do.
//     paster.paste({ .text = "Hello" });      // Sends ⌘V before it returns, if no other paste waits.
//
// The old clipboard comes back half a second after the paste, or later if the app is slow. It does not come back if the
// user copied something. If no app took the text, the text stays there, and the user can paste it. If the clipboard has
// something that Cex cannot bring back, a short text goes to the app as key presses, and the clipboard does not change.
//
// The next paste waits until the app took the text of the last one, but for two seconds at most.
#pragma once
#include "../base/async.hpp"
#include "../system/clipboard.hpp"
#include "host.hpp"

#include <list>

namespace cex {

struct Paste {
    std::string text;
    std::string file;  // The path of a file, instead of a text.
    std::string app;   // The bundle id of the app that gets it, which comes to the front first. Empty: the app in front.
    enum class Clipboard : uint8_t {
        restore,  // The old content comes back.
        keep,     // The text stays there.
        only,     // The text goes only there. No ⌘V.
    } clipboard = Clipboard::restore;
    Fn<void(Result<>)> done;  // Not after a cancel. The error is for the user; the text is on the clipboard then.
};

class Paster : NoCopy {
  public:
    explicit Paster(PasteHost & host) : host_(host) {}

    void remember();  // Copies the clipboard of the user, if it changed.
    void paste(Paste p);
    void cancel();  // The pastes that did not reach their app yet.
    bool undo() { return host_.press(key::z, mod::cmd); }

    [[nodiscard]] bool busy() const { return !jobs_.empty() || ours_; }
    // The app took the last text, and nobody changed the clipboard after that.
    [[nodiscard]] bool taken() const { return ours_ && ours_->taken && ours_->is_there(); }

  private:
    struct Job {
        Paste paste;
        Alive alive;
    };
    struct Ours : NoCopy {
        Paste                    paste;
        int64_t                  count = 0;      // The change count of the clipboard after the paste.
        bool                     taken = false;
        bool                     typed = false;  // The clipboard still has the content of the user.
        Later<Clock::time_point> free;           // Since when another text can replace this one.

        explicit Ours(Paste p) : paste(std::move(p)) {}
        ~Ours() { free.send(Clock::now()); }
        [[nodiscard]] bool is_there() const { return clipboard::change_count() == count; }
    };

    PasteHost &                          host_;
    std::list<Job>                       jobs_;        // The first one runs.
    std::unique_ptr<clipboard::Snapshot> before_;      // What the user gets back.
    int64_t                              count_ = -1;  // The change count of the clipboard for which `before_` is right.
    std::shared_ptr<Ours>                ours_;        // The last text, until the user has the old clipboard back.

    void           start_next();
    Task<>         run(Paste p, Alive::Weak job);
    Task<Result<>> send(Paste p, Alive::Weak job);
    Task<>         give_back(std::weak_ptr<Ours> ours);
    void           copy(const Paste & p);
    void           forget();
};

}  // namespace cex
