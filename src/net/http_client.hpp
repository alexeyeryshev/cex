// Requests to a server on this Mac, for example OpenCode. Every other address is an error, and the client never asks a DNS server.
//
//   const auto reply = co_await http_request({ .method = "POST", .port = 4096, .path = "/session", .authorization = "Bearer x", .body = "{}" });
//   if (reply && reply->status == 200) use(reply->body);
//
// Main thread only. A stop ends the request.
#pragma once
#include "../base/async.hpp"

namespace cex {

struct HttpRequest {
    std::string               method = "GET", host = "127.0.0.1";  // Or "localhost", or "::1".
    int                       port   = 0;
    std::string               path   = "/", authorization, body;  // The body is JSON.
    size_t                    max_reply = 1 << 20;
    std::chrono::milliseconds time      = 5s;
};
struct HttpReply {
    int         status = 0;
    std::string body;
};
enum class HttpError : uint8_t { invalid, connect, io, protocol };
template <> inline constexpr auto kNames<HttpError> =
    names<HttpError>({ { HttpError::invalid, "invalid request" }, { HttpError::connect, "no server" }, { HttpError::io, "no answer" }, { HttpError::protocol, "damaged answer" } });

Task<std::expected<HttpReply, HttpError>> http_request(HttpRequest request, std::stop_token stop = {});

}  // namespace cex
