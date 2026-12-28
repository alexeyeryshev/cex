// The program `cex`.
#include "command.hpp"

int main(int argc, char ** argv) {
    using namespace cex::cli;
    constexpr Command kCommands[] = {
        { "history|--history", {}, {}, history },
        { "--delete", {}, {}, remove_dictation },
        { "setting|--setting", {}, {}, setting },
        { "transcribe", {}, {}, transcribe_short },
        { "ctl", {}, {}, control },
    };
    const std::vector<std::string_view> words(argv + std::min(argc, 1), argv + argc);
    finish(run(kCommands, words, [&](auto &) { return become("cex-tools", words); }));
}
