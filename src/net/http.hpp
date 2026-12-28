// The parts of HTTP/1.1 that the local server and the client need, as functions without input and output.
// The other side is not trusted: a text that has more than one meaning is an error, never a guess.
#pragma once
#include "../base/core.hpp"

#include <vector>

namespace cex::http {

struct Header {
    std::string_view name, value;
};
// Everything before the empty line: the request line or the status line, and the headers.
struct Head {
    std::string_view    line;
    std::vector<Header> headers;
    [[nodiscard]] std::vector<std::string_view> all(std::string_view name) const;  // Without case.
};
inline constexpr size_t kMaxHeaders = 64;
// The error is the status for the client: 400, or 431 for too many headers.
std::expected<Head, int> parse_head(std::string_view text);

struct RequestLine {
    std::string_view method, path, query;
};
std::expected<RequestLine, int> parse_request_line(std::string_view line);
// The status of "HTTP/1.1 200 OK".
std::optional<int>      parse_status_line(std::string_view line);
std::optional<uint64_t> parse_length(std::string_view digits);
std::optional<uint64_t> parse_chunk_size(std::string_view line);  // "1A;name=value"

std::string_view reason(int status);  // "Not Found". Only for the statuses that Cex sends.

// "a+b%21" is "a b!". Damaged text stays as it is.
std::string                url_decode(std::string_view s);
std::optional<std::string> query_value(std::string_view query, std::string_view name);

}  // namespace cex::http
