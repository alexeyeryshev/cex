#include "local_api.hpp"

#include "http.hpp"

#include "../base/json.hpp"

#include <cstdlib>
#include <cstring>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

namespace cex {
namespace {

constexpr size_t kMaxRequest = 512 * 1024;

struct Server {
    std::string       secret;  // The value of the "Authorization" header.
    uint16_t          port = 0;
    LocalApi::Handler handler;
};

// "127.0.0.1", "localhost", or "[::1]", and nothing or the port of this server after it.
bool names_this_server(std::string_view host, uint16_t port) {
    const size_t           colon = host.find(':', host.starts_with('[') ? std::min(host.find(']'), host.size()) : 0);
    const std::string_view name  = host.substr(0, colon);
    return (name == "127.0.0.1" || equal_ascii(name, "localhost") || name == "[::1]") && (colon == host.npos || parse_number<unsigned>(host.substr(colon + 1)) == port);
}
// Needs the same time for each wrong secret.
bool same_secret(std::string_view a, std::string_view b) { return a.size() == b.size() && ::timingsafe_bcmp(a.data(), b.data(), a.size()) == 0; }

int status_of(IoError e) { return e == IoError::timeout ? 408 : e == IoError::too_long ? 413 : e == IoError::end ? 400 : 503; }

// The error is the status for the client.
Task<std::expected<ApiRequest, int>> read_request(Stream & s, const Server & server) {
    const auto text = co_await s.until("\r\n\r\n", kMaxRequest);
    if (!text) co_return std::unexpected(status_of(text.error()));
    const auto head = http::parse_head(*text);
    if (!head) co_return std::unexpected(head.error());
    const auto line = http::parse_request_line(head->line);
    if (!line) co_return std::unexpected(line.error());
    const auto hosts = head->all("host"), secrets = head->all("authorization"), sizes = head->all("content-length");
    if (hosts.size() > 1) co_return std::unexpected(400);
    if (!hosts.empty() && !names_this_server(hosts[0], server.port)) co_return std::unexpected(403);
    if (secrets.size() != 1 || !same_secret(secrets[0], server.secret)) co_return std::unexpected(401);

    const auto size = sizes.empty() ? 0 : http::parse_length(sizes[0]);
    if (!size || sizes.size() > 1 || !head->all("transfer-encoding").empty()) co_return std::unexpected(400);
    if (*size > kMaxRequest - text->size() - 4) co_return std::unexpected(413);
    auto body = co_await s.take(static_cast<size_t>(*size));
    if (!body) co_return std::unexpected(status_of(body.error()));
    if (!s.buffered().empty()) co_return std::unexpected(400);  // More than the header says.
    co_return ApiRequest{ std::string(line->method), std::string(line->path), std::string(line->query), std::move(*body) };
}

Task<> serve(std::shared_ptr<const Server> server, Fd client, std::stop_token stop) {
    Stream     s(std::move(client), 2s, stop);
    auto       request   = co_await read_request(s, *server);
    const bool head_only = request && request->method == "HEAD";
    ApiReply   reply{ .status = request ? 200 : request.error(), .json = {} };
    if (request && stop.stop_requested()) reply.status = 503;
    else if (request) reply = co_await server->handler(std::move(*request));
    const std::string head = std::format("HTTP/1.1 {} {}\r\n{}Content-Length: {}\r\nCache-Control: no-store\r\nConnection: close\r\nX-Content-Type-Options: nosniff\r\n\r\n", reply.status,
                                         http::reason(reply.status), reply.json.empty() ? "" : "Content-Type: application/json\r\n", reply.json.size());
    s.limit(2s);
    if (co_await s.write(head + (head_only ? "" : reply.json))) co_await s.finish();
}

std::string new_token() {
    unsigned char bytes[32];
    ::arc4random_buf(bytes, sizeof bytes);
    std::string out;
    for (const unsigned char b : bytes) std::format_to(std::back_inserter(out), "{:02x}", b);
    return out;
}

}  // namespace

Result<LocalApi> LocalApi::start(const std::string & info_path, Handler handler) {
    Fd          listener = make_socket(AF_INET);
    sockaddr_in address{ .sin_len = sizeof address, .sin_family = AF_INET, .sin_port = 0, .sin_addr = { htonl(INADDR_LOOPBACK) }, .sin_zero = {} };
    socklen_t   size = sizeof address;
    const auto  a    = reinterpret_cast<sockaddr *>(&address);
    if (!listener || ::bind(listener.fd, a, size) != 0 || ::listen(listener.fd, 16) != 0 || ::getsockname(listener.fd, a, &size) != 0) return os_error("open a port for", info_path);

    const uint16_t    port  = ntohs(address.sin_port);
    const std::string token = new_token();
    json::Writer      w;
    w.open()("version", kApiVersion)("port", port)("pid", ::getpid())("token", token).close();
    if (auto ok = write_private(info_path, w.text()); !ok) return std::unexpected(ok.error());
    auto info = OwnedFile::take(info_path);
    if (!info) return std::unexpected(info.error());

    LocalApi   api(std::move(*info), port);
    const auto server = std::make_shared<const Server>("Bearer " + token, port, std::move(handler));
    accept_clients(std::move(listener), api.stop_.get_token(), [server, stop = api.stop_.get_token()](Fd client) { return serve(server, std::move(client), stop); });
    return api;
}

}  // namespace cex
