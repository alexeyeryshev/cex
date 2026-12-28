// A small OpenCode on this Mac, for the tests: it answers from a table and remembers the requests.
//
//     FakeOpenCode server;
//     server.answers["GET /api/session"] = { 200, "[]" };
//     const auto list = wait_for(fetch_sessions(server.endpoint()));
//     CHECK_EQ(server.requests[0].line, "GET /api/session?roots=true");
#pragma once
#include "check.hpp"

#include "net/stream.hpp"
#include "router/opencode.hpp"

#include <map>
#include <netinet/in.h>
#include <ranges>
#include <sys/socket.h>

namespace cex {

struct FakeOpenCode {
    struct Request {
        std::string line, authorization, body;
    };
    std::vector<Request>                             requests;
    std::map<std::string, std::pair<int, std::string>> answers{ { "GET /api/info", { 200, R"({"version":"1.0.0","pid":7})" } } };
    int                                              port = 0;
    std::stop_source                                 stop;

    FakeOpenCode() {
        Fd          s = make_socket(AF_INET);
        sockaddr_in a{ .sin_len = sizeof a, .sin_family = AF_INET, .sin_port = 0, .sin_addr = { htonl(INADDR_LOOPBACK) }, .sin_zero = {} };
        socklen_t   n = sizeof a;
        CHECK(::bind(s.fd, reinterpret_cast<sockaddr *>(&a), n) == 0 && ::listen(s.fd, 8) == 0 && ::getsockname(s.fd, reinterpret_cast<sockaddr *>(&a), &n) == 0);
        port = ntohs(a.sin_port);
        accept_clients(std::move(s), stop.get_token(), [this](Fd client) { return serve(std::move(client)); });
    }
    ~FakeOpenCode() {
        stop.request_stop();
        run_until([] { return false; }, 0.02);
    }
    Task<> serve(Fd client) {
        Stream     s(std::move(client), 5s, stop.get_token());
        const auto head = co_await s.until("\r\n\r\n", 65'536);
        if (!head) co_return;
        Request r{ head->substr(0, head->find(" HTTP/")), {}, {} };
        size_t  length = 0;
        for (const auto line : split(*head, '\n')) {
            if (line.starts_with("Authorization: ")) r.authorization = trim(line.substr(15));
            if (line.starts_with("Content-Length: ")) length = parse_number<size_t>(trim(line.substr(16))).value_or(0);
        }
        if (auto body = co_await s.take(length)) r.body = *body;
        const auto at     = answers.find(r.line.substr(0, r.line.find('?')));
        const auto [code, body] = at == answers.end() ? std::pair(404, std::string("{}")) : at->second;
        requests.push_back(std::move(r));
        if (code) (void) co_await s.write(std::format("HTTP/1.1 {} X\r\nContent-Length: {}\r\nConnection: close\r\n\r\n{}", code, body.size(), body));
        co_await s.finish();
    }
    [[nodiscard]] router::Endpoint         endpoint() const { return { .host = "127.0.0.1", .port = port, .authorization = "Basic eA==" }; }
    [[nodiscard]] std::vector<std::string> lines() const { return requests | std::views::transform(&Request::line) | std::ranges::to<std::vector>(); }
};

}  // namespace cex
