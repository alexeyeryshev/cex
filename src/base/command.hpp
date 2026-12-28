// A part of the program `cex` that needs no app, such as `cex router status`.
//
//     CommandResult router_command(CommandWords words, ...);      // The words after "router".
//     if (!count) return { .code = 2, .err = "usage: ..." };
#pragma once
#include <span>
#include <string>
#include <string_view>

namespace cex {

using CommandWords = std::span<const std::string_view>;

struct CommandResult {
    int         code = 0;  // 1: an error. 2: the words are wrong.
    std::string out, err;  // Complete lines.
};

}  // namespace cex
