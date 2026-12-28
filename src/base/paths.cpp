#include "paths.hpp"

#include <climits>
#include <cstdlib>
#include <cstring>
#include <mach-o/dyld.h>

namespace cex {
namespace {
std::string in(std::string folder, std::string_view name) {
    if (!name.empty()) (folder += '/') += name;
    return folder;
}
}  // namespace

std::string environment(const char * name, std::string_view fallback) {
    const char * v = std::getenv(name);
    return v && *v ? v : std::string(fallback);
}
std::string home_path(std::string_view name) { return in(environment("HOME", "/"), name); }
std::string support_path(std::string_view name) { return in(home_path("Library/Application Support"), name); }
std::string data_path(std::string_view name) { return in(environment("CEX_HOME", support_path("cex")), name); }

std::string executable_dir() {
    static const std::string dir = [] {
        char     raw[PATH_MAX], real[PATH_MAX];
        uint32_t n = sizeof raw;
        if (_NSGetExecutablePath(raw, &n) != 0 || !::realpath(raw, real)) return std::string(".");
        return std::string(real, static_cast<size_t>(std::strrchr(real, '/') - real));
    }();
    return dir;
}
std::string resource_path(std::string_view name) { return in(environment("CEX_RESOURCES", executable_dir() + "/../Resources"), name); }

}  // namespace cex
