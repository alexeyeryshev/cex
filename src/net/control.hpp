// The control socket. Another program, such as `cex`, sends one line to the running app and gets one answer.
//
//   Commands commands;
//   commands.on("stop", [&] { return dictation.stop(), Reply("ok stopping"); });
//   commands.on("play", [&](std::string id) -> Reply { return player.play(id) ? Reply("ok") : fail("invalid id"); });
//   commands.on("retranscribe", [&](std::string id) -> Task<Reply> { ... });     // The answer comes later.
//   auto server = ControlServer::open(data_path("ctl.sock"));                    // Only one app can open the socket.
//   server->serve(commands);                                                     // An earlier client waits for this.
//
//   const Answer a = ask_app(data_path("ctl.sock"), "play 12", 10s);             // In the other program.
//
// The client reads the text of a reply as it is, and an error as "err MESSAGE". The prefix "framed " in a request puts
// "ok" or "err" into a line of its own before the reply, so a dictation that starts with "err" is not an error.
#pragma once
#include "private_file.hpp"
#include "stream.hpp"

#include "../base/text.hpp"

#include <map>

namespace cex {

using Reply = Result<std::string>;

// A table of commands. It must live longer than the servers that use it. Main thread only.
class Commands : NoCopy {
  public:
    // Adds a command with one or more names: "state --json|state json". The handler gets the words after the name. A handler
    // without a parameter accepts no words. It returns a `Reply` or a `Task<Reply>`.
    template <class F> void on(std::string_view names, F f) {
        constexpr bool kWords  = std::invocable<F &, std::string>;
        const auto     command = std::make_shared<const Command>(kWords, [f = std::move(f)]([[maybe_unused]] std::string words) mutable {
            if constexpr (kWords) return later(f(std::move(words)));
            else return later(f());
        });
        for (const auto name : split(names, '|')) commands_.insert_or_assign(std::string(name), command);
    }
    // Runs the command with the longest name that fits.
    [[nodiscard]] Task<Reply> run(std::string request) const;

  private:
    struct Command {
        bool                         words;
        Fn<Task<Reply>(std::string)> run;
    };
    static Task<Reply> later(Reply r) { co_return r; }
    static Task<Reply> later(Task<Reply> t) { return t; }

    std::map<std::string, std::shared_ptr<const Command>, std::less<>> commands_;
};

class ControlServer {
  public:
    static Result<ControlServer> open(const std::string & path);
    // Answers the clients. An app can open the socket first, and add its commands while it starts.
    void serve(const Commands & commands);

    ControlServer(ControlServer &&) = default;
    ~ControlServer() { stop_.request_stop(); }

  private:
    ControlServer(Fd lock, OwnedFile socket, Fd listener) : lock_(std::move(lock)), socket_(std::move(socket)), listener_(std::move(listener)) {}
    Fd               lock_;  // The app that has this lock owns the socket, so a socket without the lock is old.
    OwnedFile        socket_;
    Fd               listener_;  // Clients wait here until `serve`.
    std::stop_source stop_;
};

struct Answer {
    enum Kind : uint8_t { no_app, no_answer, error, ok } kind = no_app;
    std::string text;
    int         pid = 0;  // The process of the app.
};
// Sends a request and waits for the answer. For programs without a main loop.
Answer ask_app(const std::string & path, std::string_view request, std::chrono::milliseconds time);

}  // namespace cex
