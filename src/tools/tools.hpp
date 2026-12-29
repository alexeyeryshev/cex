// The commands of the program `cex-tools`: everything that `cex` can do. tools.cpp has the table with the names and the
// help.
//
//     cli::finish(cli::run_tool(words));      // { "vocab", "add", "Parakeet" }
#pragma once
#include "../base/json.hpp"
#include "../cli/command.hpp"

namespace cex::cli {

CommandResult run_tool(CommandWords words);

// app.cpp
CommandResult app_status(Args & args), app_start(Args & args), app_quit(Args & args), app_restart(Args & args), paste_last(Args & args), launch_at_login(Args & args), app_logs(Args & args);
CommandResult            ask_running_app(Args & args, std::string_view request);      // The mistake of the user, or the answer of the app.
std::string              status_text(const json::Value & status);                     // For a person.
// The command that starts the app of a program in `folder`, with this data folder. Empty: the program is not in an app.
std::vector<std::string> open_words(std::string_view folder, std::string_view home);
std::vector<std::string> log_words(bool follow, std::string_view last);  // For /usr/bin/log.
// speech.cpp
CommandResult transcribe(Args & args), transcribe_wav(Args & args), voice_pcm(Args & args);
// daemon.cpp
CommandResult headless_daemon(Args & args);
// data.cpp
CommandResult vocab(Args & args), modes(Args & args), api(Args & args), import_hex(Args & args);
// others.cpp: the commands that other modules have.
CommandResult meetings(Args & args), mcp(Args & args), scripts(Args & args), router(Args & args), annotate(Args & args);

}  // namespace cex::cli
