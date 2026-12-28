#include "stream.hpp"

#include <algorithm>
#include <cerrno>
#include <dispatch/dispatch.h>
#include <fcntl.h>
#include <sys/socket.h>
#include <unistd.h>

namespace cex {

bool Ready::await_ready() {
    if (stop_.stop_requested() || Clock::now() >= deadline_) return true;
    pollfd p{ fd_, events_, 0 };
    return ready_ = ::poll(&p, 1, 0) > 0;
}
void Ready::await_suspend(std::coroutine_handle<> next) {
    next_   = next;
    source_ = dispatch_source_create(events_ == POLLIN ? DISPATCH_SOURCE_TYPE_READ : DISPATCH_SOURCE_TYPE_WRITE, static_cast<uintptr_t>(fd_), 0, dispatch_get_main_queue());
    dispatch_set_context(source_, this);
    dispatch_source_set_event_handler_f(source_, [](void * p) { static_cast<Ready *>(p)->finish(true); });
    // The coroutine continues after the cancel, because it can close the socket, and the source must not use it then.
    dispatch_source_set_cancel_handler_f(source_, [](void * p) {
        const auto wait = static_cast<Ready *>(p);
        dispatch_release(wait->source_);
        wait->next_.resume();
    });
    dispatch_activate(source_);
    if (deadline_ != kNever) timer_ = Timer::once(std::max(deadline_ - Clock::now(), Clock::duration::zero()), [this] { finish(false); });
    on_stop_.emplace(stop_, OnStop{ this });
}
void Ready::finish(bool ready) {
    if (std::exchange(finished_, true)) return;
    ready_ = ready;
    dispatch_source_cancel(source_);
}

Task<IoResult<>> Stream::fill() {
    for (;;) {
        if (!co_await Ready(socket_.fd, POLLIN, deadline_, stop_)) co_return std::unexpected(late());
        const ssize_t n = [&] {
            char          part[32 * 1024];
            const ssize_t got = ::read(socket_.fd, part, sizeof part);
            if (got > 0) in_.append(part, static_cast<size_t>(got));
            return got;
        }();
        if (n > 0) co_return IoResult<>{};
        if (n == 0) co_return std::unexpected(IoError::end);
        if (errno != EINTR && errno != EAGAIN) co_return std::unexpected(IoError::failed);
    }
}
Task<IoResult<std::string>> Stream::until(std::string_view mark, size_t max) {
    for (size_t from = 0;;) {
        const size_t at = in_.find(mark, from);
        if (at != in_.npos && at + mark.size() <= max) {
            std::string text = in_.substr(0, at);
            in_.erase(0, at + mark.size());
            co_return text;
        }
        if (at != in_.npos || in_.size() >= max) co_return std::unexpected(IoError::too_long);
        from = in_.size() - std::min(in_.size(), mark.size() - 1);
        if (const auto more = co_await fill(); !more) co_return std::unexpected(more.error());
    }
}
Task<IoResult<std::string>> Stream::take(size_t bytes) {
    while (in_.size() < bytes)
        if (const auto more = co_await fill(); !more) co_return std::unexpected(more.error());
    std::string text = in_.substr(0, bytes);
    in_.erase(0, bytes);
    co_return text;
}
Task<IoResult<std::string>> Stream::rest(size_t max) {
    for (;;) {
        if (in_.size() > max) co_return std::unexpected(IoError::too_long);
        const auto more = co_await fill();
        if (!more && more.error() == IoError::end) co_return std::exchange(in_, {});
        if (!more) co_return std::unexpected(more.error());
    }
}
Task<IoResult<>> Stream::write(std::string_view data) {
    while (!data.empty()) {
        const ssize_t n = ::write(socket_.fd, data.data(), std::min<size_t>(data.size(), 64 * 1024));
        if (n > 0) data.remove_prefix(static_cast<size_t>(n));
        else if (n < 0 && errno == EAGAIN) {
            if (!co_await Ready(socket_.fd, POLLOUT, deadline_, stop_)) co_return std::unexpected(late());
        } else if (n == 0 || errno != EINTR) co_return std::unexpected(IoError::failed);
    }
    co_return IoResult<>{};
}
Task<> Stream::finish() {
    ::shutdown(socket_.fd, SHUT_WR);
    limit(250ms);
    for (size_t read = 0; read < (1 << 20); read += in_.size()) {
        in_.clear();
        if (!co_await fill()) break;
    }
}

namespace {
// An accepted socket gets the "no signal" option from the listener. The other options are for each socket.
bool prepare(int fd) { return ::fcntl(fd, F_SETFL, O_NONBLOCK) == 0 && ::fcntl(fd, F_SETFD, FD_CLOEXEC) == 0; }

struct Acceptor {
    Fd              listener;
    Fn<Task<>(Fd)> serve;
};
Task<> accept_loop(std::shared_ptr<const Acceptor> a, std::stop_token stop) {
    while (co_await Ready(a->listener.fd, POLLIN, Ready::kNever, stop)) {
        Fd client(::accept(a->listener.fd, nullptr, nullptr));
        if (client && prepare(client.fd)) co_await a->serve(std::move(client));
        // Without a free descriptor the client stays in the queue of the listener, so wait before the next try.
        else if (!client && errno != EAGAIN && errno != ECONNABORTED) co_await sleep(100ms);
    }
}
}  // namespace

Fd make_socket(int family) {
    Fd        s(::socket(family, SOCK_STREAM, 0));
    const int on = 1;
    return s && prepare(s.fd) && ::setsockopt(s.fd, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof on) == 0 ? std::move(s) : Fd();
}
void accept_clients(Fd listener, std::stop_token stop, Fn<Task<>(Fd)> serve) {
    const auto a = std::make_shared<const Acceptor>(std::move(listener), std::move(serve));
    for (int i = 0; i < 4; ++i) start(accept_loop(a, stop));
}

}  // namespace cex
