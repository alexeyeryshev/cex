#include "clock.hpp"

#include <algorithm>
#include <ctime>
#include <format>

namespace cex {

int64_t now_ms() { return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count(); }
double  ms_since(Clock::time_point t) { return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); }

std::string format_time(int64_t ms, const char * format) {
    const time_t s = static_cast<time_t>(ms / 1000);
    tm           local{};
    char         out[128];
    ::localtime_r(&s, &local);
    return { out, std::strftime(out, sizeof out, format, &local) };
}

std::string age(int64_t then, int64_t now) {
    if (then <= 0 || now <= 0 || then > now) return {};
    const int64_t min = (now - then) / 60'000;
    if (min < 1) return "just now";
    if (min < 60) return std::format("{}m ago", min);
    if (min < 24 * 60) return std::format("{}h ago", min / 60);
    return std::format("{}d ago", min / (24 * 60));
}

std::string duration_label(int64_t ms) {
    const int64_t s = ms / 1000;
    return s >= 3600 ? std::format("{}:{:02}:{:02}", s / 3600, s / 60 % 60, s % 60) : std::format("{}:{:02}", s / 60, s % 60);
}

std::string file_size_label(int64_t bytes) {
    constexpr int64_t kKilo = 1024, kMega = kKilo * 1024, kGiga = kMega * 1024;
    if (bytes < kKilo) return std::format("{} B", std::max<int64_t>(bytes, 0));
    if (bytes < kMega) return std::format("{} KB", (bytes + kKilo / 2) / kKilo);
    const int64_t unit = bytes < kGiga ? kMega : kGiga, tenths = bytes / unit * 10 + (bytes % unit * 10 + unit / 2) / unit;
    return std::format("{}.{} {}", tenths / 10, tenths % 10, unit == kMega ? "MB" : "GB");
}

}  // namespace cex
