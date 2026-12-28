#include "paths.hpp"

#include <mach-o/dyld.h>
#include <sys/stat.h>

#include <climits>
#include <cstdlib>
#include <cstring>
#include <utility>

namespace cex {
namespace {
std::string env_or(const char * name, std::string fallback) {
    const char * v = std::getenv(name);
    return v && *v ? v : std::move(fallback);
}
}  // namespace

std::string support_dir(const char * name) { return env_or("HOME", "") + "/Library/Application Support/" + name; }

std::string executable_dir() {
    char     raw[PATH_MAX], real[PATH_MAX];
    uint32_t n = sizeof raw;
    if (_NSGetExecutablePath(raw, &n) != 0 || !::realpath(raw, real)) return ".";
    return std::string(real, static_cast<size_t>(std::strrchr(real, '/') - real));
}

std::string history_path() {
    const std::string dir = env_or("CEX_HOME", support_dir("cex"));
    ::mkdir(dir.c_str(), 0700);
    return dir + "/history.cexlog";
}

std::string model_path() { return env_or("CEX_MODEL", support_dir("hex/models/parakeet-unified-en-0.6b-Q8_0.gguf")); }

}  // namespace cex
