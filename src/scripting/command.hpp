// The command line of the scripts: `cex --commands status`, `list`, `init`, `approve`, and `test`.
//
//     const CommandResult r = script_command(words);      // The words after "--commands".
//
// Needs no app. Runs the main loop until JavaScriptCore answers.
#pragma once
#include "../base/command.hpp"

namespace cex {
CommandResult script_command(CommandWords words);
}
