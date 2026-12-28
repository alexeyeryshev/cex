// The commands of the program `cex-tools`: everything that `cex` can do. tools.cpp has the table with the names and the
// help.
//
//     cli::finish(cli::run_tool(words));      // { "vocab", "add", "Parakeet" }
#pragma once
#include "../cli/command.hpp"

namespace cex::cli {

CommandResult run_tool(CommandWords words);

// speech.cpp
CommandResult transcribe(Args & args), transcribe_wav(Args & args), voice_pcm(Args & args);
// daemon.cpp
CommandResult headless_daemon(Args & args);
// data.cpp
CommandResult vocab(Args & args), modes(Args & args), api(Args & args), import_hex(Args & args);
// others.cpp: the commands that other modules have.
CommandResult meetings(Args & args), mcp(Args & args), scripts(Args & args), router(Args & args), annotate(Args & args);

}  // namespace cex::cli
