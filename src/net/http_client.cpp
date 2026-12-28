#include "http_client.hpp"

#include "http.hpp"
#include "stream.hpp"

#include "../base/text.hpp"

#include <algorithm>
#include <cerrno>
#include <netinet/in.h>
#include <sys/socket.h>

namespace cex {
namespace {

using Failure = std::unexpected<HttpError>;
constexpr size_t kMaxHead = 16 * 1024;

// A space or a line end in the path or in the header would let the caller write a second request.
bool valid(const HttpRequest & r) {
    constexpr std::string_view kMethods[] = { "GET", "POST", "PUT", "PATCH", "DELETE" };
    constexpr std::string_view kHosts[]   = { "127.0.0.1", "localhost", "::1" };
    const auto                 plain      = [](std::string_view s, char first) { return std::ranges::all_of(s, [&](char c) { return static_cast<unsigned char>(c) >= first && c != 0x7f; }); };
    return std::ranges::contains(kMethods, r.method) && std::ranges::contains(kHosts, r.host) && r.port >= 1 && r.port <= 65'535 && r.path.starts_with('/') && r.path.size() <= 4096 &&
           plain(r.path, 0x21) && r.authorization.size() <= 8192 && plain(r.authorization, 0x20) && r.body.size() <= (16 << 20) && r.max_reply >= 1 && r.max_reply <= (4 << 20);
}

std::string head_of(const HttpRequest & r) {
    return std::format("{} {} HTTP/1.1\r\nHost: {}:{}\r\n{}{}Content-Length: {}\r\nConnection: close\r\n\r\n", r.method, r.path, r.host == "::1" ? "[::1]" : r.host, r.port,
                       r.authorization.empty() ? "" : std::format("Authorization: {}\r\n", r.authorization), r.body.empty() ? "" : "Content-Type: application/json\r\n", r.body.size());
}

Task<Fd> connect(const HttpRequest & r, Clock::time_point deadline, std::stop_token stop) {
    const auto port = htons(static_cast<uint16_t>(r.port));
    const bool six  = r.host == "::1";
    Fd         s    = make_socket(six ? AF_INET6 : AF_INET);
    const sockaddr_in  v4{ .sin_len = sizeof v4, .sin_family = AF_INET, .sin_port = port, .sin_addr = { htonl(INADDR_LOOPBACK) }, .sin_zero = {} };
    const sockaddr_in6 v6{ .sin6_len = sizeof v6, .sin6_family = AF_INET6, .sin6_port = port, .sin6_flowinfo = 0, .sin6_addr = IN6ADDR_LOOPBACK_INIT, .sin6_scope_id = 0 };
    if (!s) co_return Fd();
    if (::connect(s.fd, six ? reinterpret_cast<const sockaddr *>(&v6) : reinterpret_cast<const sockaddr *>(&v4), six ? sizeof v6 : sizeof v4) == 0) co_return s;
    if (errno != EINPROGRESS || !co_await Ready(s.fd, POLLOUT, deadline, stop)) co_return Fd();
    int       error = 0;
    socklen_t size  = sizeof error;
    co_return ::getsockopt(s.fd, SOL_SOCKET, SO_ERROR, &error, &size) == 0 && error == 0 ? std::move(s) : Fd();
}

HttpError why(IoError e) { return e == IoError::timeout || e == IoError::failed ? HttpError::io : HttpError::protocol; }

Task<std::expected<std::string, HttpError>> read_chunks(Stream & s, size_t max) {
    std::string body;
    for (;;) {
        const auto line = co_await s.until("\r\n", kMaxHead);
        if (!line) co_return Failure(why(line.error()));
        const auto size = http::parse_chunk_size(*line);
        if (!size || *size > max - body.size()) co_return Failure(HttpError::protocol);
        if (*size == 0) break;
        const auto data = co_await s.take(static_cast<size_t>(*size) + 2);
        if (!data) co_return Failure(why(data.error()));
        if (!data->ends_with("\r\n")) co_return Failure(HttpError::protocol);
        body.append(*data, 0, data->size() - 2);
    }
    for (;;) {  // The headers after the body end with an empty line.
        const auto line = co_await s.until("\r\n", kMaxHead);
        if (!line) co_return Failure(why(line.error()));
        if (line->empty()) co_return body;
        if (!http::parse_head("x\r\n" + *line)) co_return Failure(HttpError::protocol);
    }
}

}  // namespace

Task<std::expected<HttpReply, HttpError>> http_request(HttpRequest r, std::stop_token stop) {
    if (!valid(r)) co_return Failure(HttpError::invalid);
    const auto time   = std::clamp<std::chrono::milliseconds>(r.time, 1ms, 30s);
    const auto end    = Clock::now() + time;
    Fd         socket = co_await connect(r, end, stop);
    if (!socket) co_return Failure(HttpError::connect);

    Stream s(std::move(socket), end - Clock::now(), stop);
    if (!co_await s.write(head_of(r) + r.body)) co_return Failure(HttpError::io);
    for (int early = 0; early <= 8; ++early) {
        const auto text = co_await s.until("\r\n\r\n", kMaxHead);
        if (!text) co_return Failure(why(text.error()));
        const auto head   = http::parse_head(*text);
        const auto status = head ? http::parse_status_line(head->line) : std::nullopt;
        if (!status) co_return Failure(HttpError::protocol);
        if (*status < 200 && *status != 101) continue;  // "100 Continue" comes before the real answer.

        const auto encodings = head->all("transfer-encoding"), lengths = head->all("content-length");
        const auto size      = lengths.empty() ? std::nullopt : http::parse_length(lengths[0]);
        const bool chunked   = !encodings.empty();
        if (std::ranges::any_of(encodings, [](auto e) { return !equal_ascii(e, "chunked"); }) || std::ranges::any_of(lengths, [&](auto l) { return !size || http::parse_length(l) != size; }))
            co_return Failure(HttpError::protocol);
        if (*status == 101 || *status == 204 || *status == 304) co_return HttpReply{ *status, {} };
        if (!chunked && size && *size > r.max_reply) co_return Failure(HttpError::protocol);

        std::expected<std::string, HttpError> body;
        if (chunked) body = co_await read_chunks(s, r.max_reply);
        else if (auto data = size ? co_await s.take(static_cast<size_t>(*size)) : co_await s.rest(r.max_reply)) body = std::move(*data);
        else body = Failure(why(data.error()));
        if (!body) co_return Failure(body.error());
        co_return HttpReply{ *status, std::move(*body) };
    }
    co_return Failure(HttpError::protocol);
}

}  // namespace cex
