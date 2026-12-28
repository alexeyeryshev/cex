#include "players.hpp"

#include "../base/apple.h"

#include <fcntl.h>

namespace cex {

std::shared_ptr<void> pause_players(const std::vector<MediaPlayer> & running, const std::string & osascript) {
    if (running.empty()) return nullptr;
    // The first script answers with the names of the players that it paused. The second script gets this answer.
    std::string pause = "set paused to {}\n", resume = "on run argv\n";
    for (const auto & p : running) {
        pause += std::format("try\nif application \"{0}\" is running then\ntell application \"{0}\"\nif {1} then\npause\nset end of paused to \"{0}\"\nend if\nend tell\nend if\nend try\n", p.name, p.playing);
        resume += std::format("try\nif item 1 of argv contains \"{0}\" and application \"{0}\" is running then\ntell application \"{0}\"\nif {1} then play\nend tell\nend if\nend try\n", p.name, p.paused);
    }
    NSPipe * pipe      = [NSPipe pipe];
    NSTask * task      = [NSTask new];
    task.executableURL = ns_url("/bin/sh");
    // `read` ends when the pipe closes.
    task.arguments      = @[ @"-c", @"paused=$(\"$1\" -e \"$2\"); read -r _; [ -z \"$paused\" ] || \"$1\" -e \"$3\" \"$paused\"", @"sh", ns(osascript), ns(pause + "return paused"), ns(resume + "end run") ];
    task.standardInput  = pipe;
    task.standardOutput = task.standardError = NSFileHandle.fileHandleWithNullDevice;
    fcntl(pipe.fileHandleForWriting.fileDescriptor, F_SETFD, FD_CLOEXEC);  // Another child process must not hold the pipe open.
    if (![task launchAndReturnError:nil]) return nullptr;
    return std::shared_ptr<void>((__bridge_retained void *) pipe.fileHandleForWriting, [](void * p) { [(__bridge_transfer NSFileHandle *) p closeAndReturnError:nil]; });
}

}  // namespace cex
