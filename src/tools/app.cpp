// The commands that take care of the running app: status, start, quit, restart, paste-last, launch-at-login, and logs. They
// have the names and the exit codes of Hex 3.9.1.
#include "tools.hpp"

#include "../base/files.hpp"
#include "../base/paths.hpp"
#include "../net/control.hpp"

#include <spawn.h>
#include <sys/event.h>
#include <sys/wait.h>
#include <thread>

extern char ** environ;

namespace cex::cli {
namespace {

using namespace std::string_view_literals;

constexpr int kNotRunning = 3;  // The exit code if there is no app.

CommandResult not_running() { return { kNotRunning, {}, "error: Cex is not running\n" }; }

// Sends a request to the app. The error is the result of the command.
std::expected<Answer, CommandResult> ask(std::string_view request, std::chrono::milliseconds time = 10s) {
    Answer answer = ask_app(data_path("ctl.sock"), request, time);
    switch (answer.kind) {
        case Answer::no_app:    return std::unexpected(not_running());
        case Answer::no_answer: return std::unexpected(failed("Cex did not answer"));
        case Answer::error:     return std::unexpected(failed("{}", trim(answer.text)));
        case Answer::ok:        break;
    }
    answer.text = trim(answer.text);
    return answer;
}

// False if the process still runs after this time.
bool wait_for_end(int pid, std::chrono::seconds limit) {
    const Fd       queue(::kqueue());
    const timespec time{ .tv_sec = limit.count(), .tv_nsec = 0 };
    struct kevent  event{};
    EV_SET(&event, static_cast<uintptr_t>(pid), EVFILT_PROC, EV_ADD | EV_ONESHOT, NOTE_EXIT, 0, nullptr);
    return ::kevent(queue.fd, &event, 1, &event, 1, &time) != 0;  // An error also counts: there is no such process.
}

// Ends the app and waits for its end. The result is empty after that.
std::optional<CommandResult> end_app(bool force) {
    const auto answer = ask(force ? "quit" : "quit if-idle");
    if (!answer) return answer.error();
    return wait_for_end(answer->pid, 60s) ? std::nullopt : std::optional(failed("Cex still finishes its work, and then it quits"));
}

bool run(std::vector<std::string> words) {
    std::vector<char *> argv;
    for (std::string & word : words) argv.push_back(word.data());
    argv.push_back(nullptr);
    pid_t pid    = 0;
    int   status = 0;
    if (::posix_spawn(&pid, argv[0], nullptr, nullptr, argv.data(), environ) != 0) return false;
    while (::waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
    return WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

// Opens the app that has this program, and waits until it answers.
CommandResult open_app() {
    const std::string folder = executable_dir();
    const auto        words  = open_words(folder, environment("CEX_HOME"));
    if (words.empty()) return failed("{} is not in an app", folder);
    const auto end = Clock::now() + 20s;
    // For a moment after the end of an app, macOS cannot open it again.
    while (!run(words))
        if (std::this_thread::sleep_for(300ms); Clock::now() > end) return failed("cannot open {}", words.back());
    for (; Clock::now() < end; std::this_thread::sleep_for(50ms))
        if (const auto answer = ask_app(data_path("ctl.sock"), "state", 20s); answer.kind == Answer::ok) return say("Cex runs (process {})", answer.pid);
    return failed("Cex did not answer");
}

}  // namespace

CommandResult ask_running_app(Args & args, std::string_view request) {
    if (const auto why = args.mistake()) return wrong(*why);
    const auto answer = ask(request);
    return answer ? say("{}", answer->text) : answer.error();
}

std::vector<std::string> open_words(std::string_view folder, std::string_view home) {
    constexpr auto kInside = "/Contents/MacOS"sv;
    if (!folder.ends_with(kInside)) return {};
    std::vector<std::string> words{ "/usr/bin/open", "-g" };  // The app does not come to the front.
    if (!home.empty()) words.emplace_back("--env"), words.push_back(std::format("CEX_HOME={}", home));
    words.emplace_back(folder.substr(0, folder.size() - kInside.size()));
    return words;
}

std::string status_text(const json::Value & s) {
    const auto  part    = [&](std::string_view key) { return s.find(key) ? *s.find(key) : json::Value(); };
    const auto  meeting = part("meeting"), model = part("model"), permissions = part("permissions");
    std::string text    = std::format("Cex {} runs (process {}, {})\n", s.str("app_version"), s.num("pid"), file_size_label(static_cast<int64_t>(s.num("memory_footprint_bytes"))));
    const auto  line    = [&](std::string_view name, std::string_view value) { std::format_to(std::back_inserter(text), "{:<14}{}\n", name, value); };
    line("dictation", s.str("dictation"));
    line("meeting", meeting.str("id").empty() ? meeting.str("state") : std::format("{} \"{}\", {}", meeting.str("state"), meeting.str("title"), duration_label(static_cast<int64_t>(meeting.num("elapsed_seconds")) * 1000)));
    line("model", model.str("name").empty() ? "none" : std::format("{} ({})", model.str("name"), model.str("state")));
    line("shortcuts", s.str("shortcuts"));
    if (const auto * all = permissions.object())
        for (const auto & [name, access] : *all) line(all->begin()->first == name ? "permissions" : "", std::format("{} {}", replace_all(name, "_", " "), access.string() ? *access.string() : ""));
    text.pop_back();
    return text;
}

CommandResult app_status(Args & args) {
    const bool json = args.flag("--json");
    if (const auto why = args.mistake()) return wrong(*why);
    const auto answer = ask("status");
    if (!answer && answer.error().code == kNotRunning) return { kNotRunning, json ? "{\"running\":false}\n" : "Cex is not running\n", {} };
    if (!answer) return answer.error();
    const auto status = json ? std::nullopt : json::parse(answer->text);
    return say("{}", status ? status_text(*status) : answer->text);
}
CommandResult app_start(Args & args) {
    if (const auto why = args.mistake()) return wrong(*why);
    const auto answer = ask("state");
    if (answer) return say("Cex runs already (process {})", answer->pid);
    return answer.error().code == kNotRunning ? open_app() : answer.error();
}
CommandResult app_quit(Args & args) {
    const bool force = args.flag("--force");
    if (const auto why = args.mistake()) return wrong(*why);
    const auto refused = end_app(force);
    return refused ? *refused : say("Cex quit");
}
CommandResult app_restart(Args & args) {
    const bool force = args.flag("--force");
    if (const auto why = args.mistake()) return wrong(*why);
    const auto refused = end_app(force);
    return refused && refused->code != kNotRunning ? *refused : open_app();
}
CommandResult paste_last(Args & args) { return ask_running_app(args, "paste-last"); }
CommandResult launch_at_login(Args & args) {
    const auto word = args.word().value_or("");
    return !word.empty() && word != "on" && word != "off" ? wrong("expected on or off") : ask_running_app(args, std::format("launch-at-login {}", word));
}

std::vector<std::string> log_words(bool follow, std::string_view last) {
    std::vector<std::string> words{ follow ? "stream" : "show", "--style", "compact", "--predicate", "subsystem == \"local.cex\"" };
    if (!follow) words.emplace_back("--last"), words.emplace_back(last);
    return words;
}
CommandResult app_logs(Args & args) {
    const bool follow = args.flag("-f");
    const auto last   = args.value("--last", [](std::string_view s) {
        const auto n = parse_number<uint32_t>(s.substr(0, s.size() - !s.empty()));
        return n && *n && "mhd"sv.contains(s.back()) ? std::optional(s) : std::nullopt;
    }, "a time such as 30m, 1h, or 2d");
    if (const auto why = args.mistake()) return wrong(*why);
    const auto words = log_words(follow, last.value_or("1h"));
    return become("/usr/bin/log", std::vector<std::string_view>(words.begin(), words.end()));
}

}  // namespace cex::cli
