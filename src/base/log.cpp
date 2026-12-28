#include "log.hpp"

#include <os/log.h>

#include <cstdio>
#include <cstdlib>

void cex::write_log(std::string_view m) {
    static const os_log_t channel = os_log_create("local.cex", "app");
    static const bool     print   = std::getenv("CEX_VERBOSE") != nullptr;
    os_log(channel, "%{public}.*s", static_cast<int>(m.size()), m.data());
    if (print) std::fprintf(stderr, "[cex] %.*s\n", static_cast<int>(m.size()), m.data());
}
