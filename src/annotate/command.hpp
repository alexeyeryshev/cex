// `cex annotate ...`: looks at annotations without the app.
//
//     const CommandResult r = annotate_command(args, data_path("annotations"));
//     std::print("{}", r.out);
#pragma once
#include "../base/command.hpp"

namespace cex {

CommandResult annotate_command(CommandWords args, std::string root);

}  // namespace cex
