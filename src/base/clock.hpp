// Time, and the short labels for times and sizes. Wall-clock times are milliseconds since 1970. Steady times are `Clock::time_point`.
#pragma once
#include <chrono>
#include <cstdint>
#include <string>

namespace cex {

using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

int64_t now_ms();
double  ms_since(Clock::time_point t);
// Local time in the format of `strftime`.
std::string format_time(int64_t ms, const char * format);
// "just now", "4m ago", "2h ago", "3d ago". Empty if a time is not valid.
std::string age(int64_t then_ms, int64_t now_ms);
// "0:18", "12:04", "1:02:03".
std::string duration_label(int64_t ms);
// "812 B", "2 KB", "1.5 MB".
std::string file_size_label(int64_t bytes);

}  // namespace cex
