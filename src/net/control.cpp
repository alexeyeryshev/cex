#include "control.hpp"

#include <cerrno>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

namespace cex {
namespace {

constexpr size_t kMaxRequest = 4096;

std::optional<sockaddr_un> address_of(const std::string & path) {
    sockaddr_un a{ .sun_len = sizeof a, .sun_family = AF_UNIX, .sun_path = {} };
    if (path.empty() || path.size() >= sizeof a.sun_path || path.contains('\0')) return {};
    path.copy(a.sun_path, path.size());
    return a;
}

Task<std::string> answer(const Commands & commands, std::string line) {
    const std::string_view request = valid_utf8(line) ? trim(line) : "<invalid utf-8>";
    const bool             framed  = request.starts_with("framed ");
    const Reply            reply   = co_await commands.run(std::string(framed ? request.substr(7) : request));
    std::string            text    = reply ? *reply : "err " + reply.error().message;
    if (!text.ends_with('\n')) text += '\n';
    co_return (framed ? reply ? "ok\n" : "err\n" : "") + text;
}

Task<> serve_client(const Commands & commands, Fd client, std::stop_token stop) {
    uid_t user  = 0;
    gid_t group = 0;
    if (::getpeereid(client.fd, &user, &group) != 0 || user != ::geteuid()) co_return;
    Stream s(std::move(client), 2s, stop);
    auto   line = co_await s.until("\n", kMaxRequest);
    if (!line && line.error() == IoError::end && !s.buffered().empty()) line = s.buffered();  // The end of the input also ends the request.
    if (!line && line.error() != IoError::too_long) co_return;
    const std::string text = line ? co_await answer(commands, std::move(*line)) : "err request too long\n";
    s.limit(2s);
    if (co_await s.write(text)) co_await s.finish();
}

}  // namespace

Task<Reply> Commands::run(std::string request) const {
    const std::string_view         text = trim(request);
    std::shared_ptr<const Command> command;
    std::string_view               words;
    for (size_t end = 0; end < text.size();) {
        end = std::min(text.find(' ', end + 1), text.size());
        if (const auto it = commands_.find(text.substr(0, end)); it != commands_.end()) command = it->second, words = trim(text.substr(end));
    }
    if (command && (command->words || words.empty())) co_return co_await command->run(std::string(words));
    std::string names;
    for (const auto & [name, _] : commands_) names += (names.empty() ? "" : "|") + name;
    co_return fail("unknown command ({})", names);
}

Result<ControlServer> ControlServer::open(const std::string & path) {
    const auto address = address_of(path);
    if (!address) return fail("the path of the control socket is not valid: {}", path);
    if (auto made = make_folders(folder_of(path)); !made) return std::unexpected(made.error());
    const std::string lock_path = path + ".lock";
    Fd                lock(::open(lock_path.c_str(), O_RDWR | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0600));
    if (!lock) return os_error("open", lock_path);
    if (::flock(lock.fd, LOCK_EX | LOCK_NB) != 0) return errno == EWOULDBLOCK ? fail("another program uses {}", path) : os_error("lock", lock_path);

    struct stat old{};
    if (::lstat(path.c_str(), &old) == 0) {
        if (!S_ISSOCK(old.st_mode)) return fail("{} is not a socket", path);
        ::unlink(path.c_str());
    }
    // Nobody can connect before `listen`, so the socket is private from the start.
    Fd listener = make_socket(AF_UNIX);
    if (!listener || ::bind(listener.fd, reinterpret_cast<const sockaddr *>(&*address), sizeof *address) != 0 || ::chmod(path.c_str(), 0600) != 0 || ::listen(listener.fd, 8) != 0)
        return os_error("open", path);
    auto socket = OwnedFile::take(path);
    if (!socket) return std::unexpected(socket.error());
    return ControlServer(std::move(lock), std::move(*socket), std::move(listener));
}
void ControlServer::serve(const Commands & commands) {
    accept_clients(std::move(listener_), stop_.get_token(), [&commands, stop = stop_.get_token()](Fd client) { return serve_client(commands, std::move(client), stop); });
}

Answer ask_app(const std::string & path, std::string_view request, std::chrono::milliseconds time) {
    const auto address = address_of(path);
    const Fd   s       = make_socket(AF_UNIX);
    if (!address || !s || ::connect(s.fd, reinterpret_cast<const sockaddr *>(&*address), sizeof *address) != 0) return {};

    pid_t     pid  = 0;
    socklen_t size = sizeof pid;
    ::getsockopt(s.fd, SOL_LOCAL, LOCAL_PEERPID, &pid, &size);

    const auto end  = Clock::now() + time;
    const auto wait = [&](short events) {
        pollfd     p{ s.fd, events, 0 };
        const auto left = std::chrono::ceil<std::chrono::milliseconds>(end - Clock::now()).count();
        return left > 0 && ::poll(&p, 1, static_cast<int>(left)) > 0;
    };
    const std::string message = std::format("framed {}\n", request);
    for (std::string_view left = message; !left.empty();) {
        const ssize_t n = ::write(s.fd, left.data(), left.size());
        if (n > 0) left.remove_prefix(static_cast<size_t>(n));
        else if (!wait(POLLOUT)) return { Answer::no_answer, {}, pid };
    }
    std::string text;
    for (ssize_t n = 1; n != 0;) {
        char part[16 * 1024];
        if (!wait(POLLIN)) return { Answer::no_answer, {}, pid };
        n = ::read(s.fd, part, sizeof part);
        if (n > 0) text.append(part, static_cast<size_t>(n));
        else if (n < 0 && errno != EAGAIN && errno != EINTR) return { Answer::no_answer, {}, pid };
    }
    if (text.starts_with("ok\n")) return { Answer::ok, text.substr(3), pid };
    if (text.starts_with("err\nerr ")) return { Answer::error, text.substr(8), pid };
    return { Answer::no_answer, {}, pid };
}

}  // namespace cex
