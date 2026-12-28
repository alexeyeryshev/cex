#include "http.hpp"

#include "../base/text.hpp"

#include <algorithm>

namespace cex::http {
namespace {
bool visible(std::string_view s) {
    return !s.empty() && std::ranges::all_of(s, [](char c) { return c > 0x20 && c < 0x7f; });
}
// A line end inside a line, or a zero byte, can have another meaning for another program.
bool clean(std::string_view s) { return s.find_first_of(std::string_view("\r\n\0", 3)) == s.npos; }
std::string_view trim_blanks(std::string_view s) {
    const auto blank = [](char c) { return c == ' ' || c == '\t'; };
    while (!s.empty() && blank(s.front())) s.remove_prefix(1);
    while (!s.empty() && blank(s.back())) s.remove_suffix(1);
    return s;
}
}  // namespace

std::vector<std::string_view> Head::all(std::string_view name) const {
    std::vector<std::string_view> out;
    for (const Header & h : headers)
        if (equal_ascii(h.name, name)) out.push_back(h.value);
    return out;
}

std::expected<Head, int> parse_head(std::string_view text) {
    const auto next_line = [&] {
        const size_t           end  = text.find("\r\n");
        const std::string_view line = text.substr(0, end);
        text.remove_prefix(end == text.npos ? text.size() : end + 2);
        return line;
    };
    Head head{ .line = next_line(), .headers = {} };
    if (head.line.empty() || !clean(head.line)) return std::unexpected(400);
    while (!text.empty()) {
        const std::string_view line = next_line();
        if (head.headers.size() == kMaxHeaders) return std::unexpected(431);
        const size_t colon = line.find(':');
        if (colon == line.npos || !visible(line.substr(0, colon)) || !clean(line)) return std::unexpected(400);
        head.headers.push_back({ line.substr(0, colon), trim_blanks(line.substr(colon + 1)) });
    }
    return head;
}

std::expected<RequestLine, int> parse_request_line(std::string_view line) {
    std::vector<std::string_view> parts = split(line, ' ');
    std::erase(parts, "");
    if (line.starts_with(' ') || line.ends_with(' ') || parts.size() != 3 || (parts[2] != "HTTP/1.1" && parts[2] != "HTTP/1.0")) return std::unexpected(400);
    const std::string_view method = parts[0], target = parts[1];
    if (method.size() > 16 || target.size() > 2048 || !target.starts_with('/') || !visible(method) || !visible(target)) return std::unexpected(400);
    const size_t query = target.find('?');
    return RequestLine{ method, target.substr(0, query), query == target.npos ? "" : target.substr(query + 1) };
}
std::optional<int> parse_status_line(std::string_view line) {
    // "HTTP/1.x 200", then the end or a space.
    if (!line.starts_with("HTTP/1.") || line.size() < 12 || !is_digit(line[7]) || line[8] != ' ' || (line.size() > 12 && line[12] != ' ')) return {};
    const auto status = parse_number<unsigned>(line.substr(9, 3));
    return status && *status >= 100 && *status <= 599 ? std::optional(static_cast<int>(*status)) : std::nullopt;
}
std::optional<uint64_t> parse_length(std::string_view digits) { return parse_number<uint64_t>(digits); }
std::optional<uint64_t> parse_chunk_size(std::string_view line) {
    const std::string_view digits = line.substr(0, line.find(';'));
    uint64_t               size   = 0;
    const auto             r      = std::from_chars(digits.data(), digits.data() + digits.size(), size, 16);
    return clean(line) && !digits.empty() && r.ec == std::errc{} && r.ptr == digits.data() + digits.size() ? std::optional(size) : std::nullopt;
}

std::string_view reason(int status) {
    constexpr std::pair<int, std::string_view> kReasons[] = {
        { 200, "OK" },
        { 400, "Bad Request" },
        { 401, "Unauthorized" },
        { 403, "Forbidden" },
        { 404, "Not Found" },
        { 408, "Request Timeout" },
        { 413, "Content Too Large" },
        { 422, "Unprocessable Content" },
        { 431, "Request Header Fields Too Large" },
        { 500, "Internal Server Error" },
        { 501, "Not Implemented" },
        { 503, "Service Unavailable" },
    };
    const auto found = std::ranges::find(kReasons, status, &std::pair<int, std::string_view>::first);
    return found == std::end(kReasons) ? "Error" : found->second;
}

std::string url_decode(std::string_view s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        unsigned   byte = 0;
        const auto pair = s.substr(std::min(i + 1, s.size()), 2);
        if (s[i] == '%' && pair.size() == 2 && std::from_chars(pair.data(), pair.data() + 2, byte, 16).ptr == pair.data() + 2) out += static_cast<char>(byte), i += 2;
        else out += s[i] == '+' ? ' ' : s[i];
    }
    return valid_utf8(out) ? out : std::string(s);
}
std::optional<std::string> query_value(std::string_view query, std::string_view name) {
    for (const auto part : split(query, '&')) {
        const size_t equals = part.find('=');
        if (!part.empty() && url_decode(part.substr(0, equals)) == name) return equals == part.npos ? "" : url_decode(part.substr(equals + 1));
    }
    return {};
}

}  // namespace cex::http
