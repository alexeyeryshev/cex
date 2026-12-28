// Gets a small file from the internet into memory.
//
//     const auto text = co_await fetch({ .url = url, .max_bytes = 256 << 10, .time = 60s, .agent = "cex/beta/0.2.0" }, stop);
//     if (!text) co_return;             // Every problem is the same for the caller. The log has the reason.
//
// Only HTTPS, with at most 5 redirects. Main thread only.
#pragma once
#include "../base/async.hpp"

namespace cex {

struct FetchRequest {
    std::string          url;
    size_t               max_bytes = 0;
    std::chrono::seconds time{};
    std::string          agent;
    bool                 loopback = false;  // Also accept http:// to this Mac, without redirects. For tests.
};
Task<std::optional<std::string>> fetch(FetchRequest request, std::stop_token stop);

}  // namespace cex
