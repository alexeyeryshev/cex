// Diagnostic messages for the unified log (`log stream --predicate 'subsystem == "local.cex"'`).
// CEX_VERBOSE=1 also prints them. Never log what the user says or types.
#pragma once
#include <format>
#include <string_view>

namespace cex {
void write_log(std::string_view message);
template <class... A> void log(std::format_string<A...> f, A &&... a) { write_log(std::format(f, std::forward<A>(a)...)); }
}  // namespace cex
