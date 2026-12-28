// Sends annotations to a session of OpenCode on this Mac.
//
//     Router router({ .folder = [&] { return captures.store.root() + "/annotation-router"; }, .read = annotate::read_parcel });
//     if (const auto sessions = co_await router.sessions()) {                       // No value: OpenCode does not run.
//         const auto d    = router::decide(router.state().config(), context, *sessions);
//         const auto sent = co_await router.deliver({ .dir = dir, .session = d.session, .title = d.title, .context = context });
//         show(sent.text);
//         if (undo) show((co_await router.take_back(sent)).text);
//     }
//
// Main thread only. A delivery that fails waits in a folder until `retry_all` sends it.
#pragma once
#include "../base/paths.hpp"
#include "../base/signal.hpp"
#include "state.hpp"

namespace cex {
namespace router {

// What to send, and where to.
struct Order {
    std::string dir, capture_id, session, title, via;
    Context     context;           // Where the user made the annotation: the next choice starts from this one.
    bool        remember = false;  // Save a rule for this place.
};
struct Outcome {
    bool        ok = false;
    std::string text;        // For the user.
    Record      record;
    std::string message_id;  // Of the message in OpenCode, for the undo.
};
struct Undone {
    enum Kind : uint8_t { failed, kept, taken_back } kind = failed;  // `kept`: the session stopped, but it has the message.
    std::string text;
};

// One delivery, or its undo, without a router. For a program without an app.
Task<Outcome> send(State state, Endpoint server, ReadParcel read, Order order, int64_t now);
Task<Undone>  take_back(State state, Endpoint server, Outcome sent, int64_t now);

// "Retried 1/2 queued deliveries (1 skipped, already sending)"
std::string retry_note(size_t sent, size_t total, size_t skipped, size_t files_left);

}  // namespace router

class Router : NoCopy {
  public:
    struct Options {
        std::function<std::string()>      folder;  // For the files of the router. It can move with the folder of the captures.
        router::ReadParcel                read;
        std::function<router::Endpoint()> server = router::find_endpoint;
        std::function<int64_t()>          now    = now_ms;
        std::string                       home   = home_path();
    };
    explicit Router(Options options) : options_(std::move(options)) {}

    [[nodiscard]] router::State       state() const { return router::State(options_.folder()); }
    [[nodiscard]] const std::string & home() const { return options_.home; }
    // False if the file does not accept the change.
    bool change(const Fn<void(router::Config &)> & edit);
    // A new annotation goes out by itself if a rule of the user decides.
    [[nodiscard]] bool automatic() const;
    std::string        set_automatic(bool on);  // Returns a text for the user.

    // The open sessions, or no value if OpenCode does not run.
    Task<std::optional<std::vector<router::Session>>> sessions();
    Task<router::Outcome>                             deliver(router::Order order);
    Task<router::Undone>                              take_back(router::Outcome sent);
    Task<std::string>                                 retry_all();  // Returns a text for the user.

    [[nodiscard]] bool delivering() const { return !sending_.empty(); }  // The app must not quit now.

    Signal<> changed;  // The rules, or the list of failed deliveries.

  private:
    Options                  options_;
    std::vector<std::string> sending_;  // The folders of the annotations on their way.
    bool                     retrying_ = false;
    Alive                    alive_;
};

}  // namespace cex
