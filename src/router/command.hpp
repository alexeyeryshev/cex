// The command line of the router: `cex router status`, `cex router send DIR SESSION`, and so on.
//
//     const CommandResult r = router_command(args, folder, annotate::read_parcel);      // Without "router".
//     print(r.out); print_error(r.err); return r.code;
//
// Needs no app. The commands that talk to OpenCode run the main loop until the answer arrives.
#pragma once
#include "../base/command.hpp"
#include "router.hpp"

namespace cex {

// `folder` is the folder of the router, if the user does not give `--dir`.
CommandResult router_command(CommandWords args, std::string folder, router::ReadParcel read);

}  // namespace cex
