// The program `cex-tools`. Users start it with `cex`.
#include "tools.hpp"

int main(int argc, char ** argv) {
    const std::vector<std::string_view> words(argv + std::min(argc, 1), argv + argc);
    cex::cli::finish(cex::cli::run_tool(words));
}
