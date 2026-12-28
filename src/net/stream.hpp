// Sockets as coroutines. No thread waits: the main queue continues a coroutine when its socket is ready.
//
//   Task<> greet(Fd client, std::stop_token stop) {
//       Stream s(std::move(client), 2s, stop);
//       if (const auto name = co_await s.until("\n", 4096)) (void)co_await s.write("hello " + *name + "\n");
//   }
//   accept_clients(std::move(listener), stop, [stop](Fd client) { return greet(std::move(client), stop); });
//
// Main thread only. A stop ends every wait, but the object that started the work can be gone then. A coroutine
// therefore owns everything that it uses after a wait.
#pragma once
#include "../base/async.hpp"
#include "../base/files.hpp"

#include <poll.h>
#include <stop_token>

namespace cex {

// `co_await Ready(fd, POLLIN, deadline, stop)` is true if the socket can read, and false after the deadline or a stop.
class Ready : NoCopy {
  public:
    static constexpr auto kNever = Clock::time_point::max();

    Ready(int fd, short events, Clock::time_point deadline, std::stop_token stop) : fd_(fd), events_(events), deadline_(deadline), stop_(std::move(stop)) {}
    bool await_ready();
    void await_suspend(std::coroutine_handle<> next);
    bool await_resume() const { return ready_; }

  private:
    struct OnStop {
        Ready * wait;
        void    operator()() const { wait->finish(false); }
    };
    void finish(bool ready);

    int                                       fd_;
    short                                     events_;
    Clock::time_point                         deadline_;
    std::stop_token                           stop_;
    std::coroutine_handle<>                   next_;
    dispatch_source_s *                       source_ = nullptr;
    Timer                                     timer_;
    std::optional<std::stop_callback<OnStop>> on_stop_;
    bool                                      ready_ = false, finished_ = false;
};

enum class IoError : uint8_t { timeout, end, failed, too_long };
template <class T = void> using IoResult = std::expected<T, IoError>;

// A connection with one time limit for all its calls.
class Stream : NoCopy {
  public:
    Stream(Fd socket, std::chrono::nanoseconds time, std::stop_token stop) : socket_(std::move(socket)), stop_(std::move(stop)) { limit(time); }
    void limit(std::chrono::nanoseconds time) { deadline_ = Clock::now() + time; }

    // Reads the text before `mark`, and removes both from the stream. `max` counts both.
    Task<IoResult<std::string>> until(std::string_view mark, size_t max);
    Task<IoResult<std::string>> take(size_t bytes);
    Task<IoResult<std::string>> rest(size_t max);
    Task<IoResult<>>            write(std::string_view data);
    // Ends the answer. A close with unread input would delete an answer that is on its way, so this reads the input first.
    Task<> finish();

    // The input that no call took yet.
    [[nodiscard]] const std::string & buffered() const { return in_; }

  private:
    Task<IoResult<>> fill();
    [[nodiscard]] IoError late() const { return stop_.stop_requested() ? IoError::failed : IoError::timeout; }

    Fd                socket_;
    std::stop_token   stop_;
    Clock::time_point deadline_;
    std::string       in_;
};

// A new socket that does not wait, that a child process does not get, and that raises no signal.
Fd make_socket(int family);
// Runs `serve` for each client until a stop. A few clients run at the same time, so a slow one does not stop the others.
void accept_clients(Fd listener, std::stop_token stop, Fn<Task<>(Fd)> serve);

}  // namespace cex
