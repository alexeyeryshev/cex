#include "outside.hpp"

#include "../base/async.hpp"
#include "../base/files.hpp"
#include "../base/json.hpp"
#include "../base/paths.hpp"

#include <cerrno>
#include <csignal>
#include <cstring>
#include <fcntl.h>
#include <mutex>
#include <spawn.h>
#include <sys/event.h>
#include <sys/wait.h>
#include <unistd.h>

namespace cex {
namespace {

struct State {
    std::mutex              lock;
    Fn<void(std::string)>   reply;
    pid_t                   program = 0;
};

struct Pipe {
    Fd read, write;
    Pipe() {
        if (int ends[2]; pipe(ends) == 0) read = Fd(ends[0]), write = Fd(ends[1]);
        for (const int fd : { read.fd, write.fd }) fcntl(fd, F_SETFD, FD_CLOEXEC);
    }
};

std::string make_reply(std::string_view error, int code, bool killed, std::string_view out, std::string_view errors) {
    json::Writer w;
    w.open()("error", error)("code", code)("killed", killed)("stdout", repair_utf8(out))("stderr", repair_utf8(errors)).close();
    return w.text();
}

// Starts the program in its own process group, with a small environment: a script does not see the environment of the app.
Result<pid_t> spawn(const json::Value & request, const std::string & folder, const Pipe & in, const Pipe & out, const Pipe & errors) {
    std::vector<std::string> texts;
    for (const auto & argument : request.list("arguments")) texts.push_back(argument.string() ? *argument.string() : "");
    const size_t count = texts.size();
    texts.insert(texts.end(), { "PATH=/opt/homebrew/bin:/usr/local/bin:/usr/bin:/bin:/usr/sbin:/sbin", "HOME=" + home_path(), "TMPDIR=" + environment("TMPDIR", "/tmp"), "LANG=en_US.UTF-8" });
    for (const auto & pair : request.list("env")) {
        const auto * values = pair.array();
        if (!values || values->size() != 2 || !(*values)[0].string() || !(*values)[1].string()) continue;
        const auto entry = *(*values)[0].string() + "=";
        std::erase_if(texts, [&, i = size_t(0)](const auto & text) mutable { return i++ >= count && text.starts_with(entry); });
        texts.push_back(entry + *(*values)[1].string());
    }
    std::vector<char *> arguments, variables;
    for (size_t i = 0; i < texts.size(); ++i) (i < count ? arguments : variables).push_back(texts[i].data());
    if (arguments.empty()) return fail("exec requires a program");
    arguments.push_back(nullptr), variables.push_back(nullptr);

    posix_spawn_file_actions_t actions;
    posix_spawnattr_t          attributes;
    posix_spawn_file_actions_init(&actions), posix_spawnattr_init(&attributes);
    const Defer free([&] { posix_spawn_file_actions_destroy(&actions), posix_spawnattr_destroy(&attributes); });
    posix_spawn_file_actions_adddup2(&actions, in.read.fd, 0);
    posix_spawn_file_actions_adddup2(&actions, out.write.fd, 1);
    posix_spawn_file_actions_adddup2(&actions, errors.write.fd, 2);
    const auto cwd = request.str("cwd");
    posix_spawn_file_actions_addchdir_np(&actions, (cwd.empty() ? folder : cwd).c_str());
    posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETPGROUP | POSIX_SPAWN_CLOEXEC_DEFAULT | POSIX_SPAWN_SETSIGMASK | POSIX_SPAWN_SETSIGDEF);
    sigset_t none, all;
    sigemptyset(&none), sigfillset(&all);
    posix_spawnattr_setsigmask(&attributes, &none), posix_spawnattr_setsigdefault(&attributes, &all);

    pid_t     program = 0;
    const int error   = posix_spawn(&program, arguments[0], &actions, &attributes, arguments.data(), variables.data());
    if (error) return fail("cannot start {}: {}", arguments[0], strerror(error));
    return program;
}

std::string run(const json::Value & request, const std::string & folder, State & state) {
    Pipe       in, out, errors;
    const auto spawned = [&] {
        const std::scoped_lock _(state.lock);  // `Work` stops the program before this place or after it, but not between the two lines.
        auto                   result = state.reply ? spawn(request, folder, in, out, errors) : fail("stopped");
        if (result) state.program = *result;
        return result;
    }();
    if (!spawned) return make_reply(spawned.error().message, ENOENT, false, "", "");
    const pid_t program = *spawned;
    in.read = Fd(), out.write = Fd(), errors.write = Fd();

    const auto   input = request.str("input");
    const auto   limit = static_cast<size_t>(request.num("maxBuffer"));
    const auto   timeout = std::chrono::milliseconds(request.num("timeout"));
    std::string  texts[2];
    Fd * const   pipes[2] = { &out.read, &errors.read };
    size_t       written  = 0;
    const Fd     queue(kqueue());
    struct kevent changes[4];
    EV_SET(&changes[0], static_cast<uintptr_t>(program), EVFILT_PROC, EV_ADD, NOTE_EXIT, 0, nullptr);
    EV_SET(&changes[1], static_cast<uintptr_t>(out.read.fd), EVFILT_READ, EV_ADD, 0, 0, nullptr);
    EV_SET(&changes[2], static_cast<uintptr_t>(errors.read.fd), EVFILT_READ, EV_ADD, 0, 0, nullptr);
    EV_SET(&changes[3], static_cast<uintptr_t>(in.write.fd), EVFILT_WRITE, EV_ADD, 0, 0, nullptr);
    fcntl(in.write.fd, F_SETNOSIGPIPE, 1);

    bool exited = false, killed = false;
    int  count    = 4;
    auto deadline = Clock::now() + timeout;
    while (!exited || out.read || errors.read) {
        const auto      left = std::max(deadline - Clock::now(), Clock::duration::zero());
        const timespec  wait{ static_cast<time_t>(left / 1s), static_cast<long>((left % 1s).count()) };
        struct kevent   events[4];
        const int       n = kevent(queue.fd, changes, std::exchange(count, 0), events, 4, &wait);
        if (Clock::now() >= deadline) {  // Also for a program that always writes.
            if (exited) break;  // Another process has the pipes. Its output is not important.
            kill(-program, killed ? SIGKILL : SIGTERM);
            killed   = true;
            deadline = Clock::now() + 200ms;
        }
        for (const auto & event : std::span(events, static_cast<size_t>(std::max(n, 0)))) {
            if (event.filter == EVFILT_PROC) {  // Also the error for a program that is too fast.
                exited   = true;
                deadline = Clock::now() + 200ms;
            } else if (event.filter == EVFILT_READ) {
                const size_t i = event.ident == static_cast<uintptr_t>(errors.read.fd);
                char         buffer[65536];
                const auto   got = read(pipes[i]->fd, buffer, sizeof buffer);
                if (got <= 0) *pipes[i] = Fd();
                else if (texts[i].size() <= limit) texts[i].append(buffer, static_cast<size_t>(got));  // The rest is lost, but the program continues.
            } else if (in.write) {
                const auto n_put = written < input.size() && !(event.flags & (EV_EOF | EV_ERROR)) ? write(in.write.fd, input.data() + written, std::min(input.size() - written, static_cast<size_t>(event.data))) : -1;
                if (n_put > 0) written += static_cast<size_t>(n_put);
                if (n_put < 0 || written == input.size()) in.write = Fd();
            }
        }
    }
    int status = 0;
    {
        const std::scoped_lock _(state.lock);
        waitpid(program, &status, 0);
        state.program = 0;
    }
    const int  code  = WIFSIGNALED(status) ? WTERMSIG(status) : WEXITSTATUS(status);
    const auto error = killed ? std::format("Command timed out after {} ms", timeout.count()) : code ? std::format("Command exited with code {}", code) : "";
    return make_reply(error, code, killed, cut(texts[0], limit), cut(texts[1], limit));
}

}  // namespace

Work run_program(const std::string & request, const std::string & folder, Fn<void(std::string)> reply) {
    auto state   = std::make_shared<State>();
    state->reply = std::move(reply);
    in_background([state, folder, request = json::parse(request).value_or(json::Value{})] {
        auto                   text = run(request, folder, *state);
        const std::scoped_lock _(state->lock);
        if (state->reply) state->reply(std::move(text));
    });
    return Work([state] {
        const std::scoped_lock _(state->lock);
        state->reply = nullptr;
        if (state->program) kill(-state->program, SIGTERM);
    });
}

}  // namespace cex
