#include "check.hpp"

#include "net/api.hpp"
#include "net/http.hpp"
#include "net/http_client.hpp"
#include "net/store_commands.hpp"

#include <fcntl.h>
#include <future>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <thread>

namespace cex {
namespace {

// --- Clients and servers that wait. They run on another thread, because the code under test runs on the main thread.

template <class F> auto in_thread(F f) {
    auto result = std::async(std::launch::async, std::move(f));
    CHECK(run_until([&] { return result.wait_for(0s) == std::future_status::ready; }, 10));
    return result.get();
}

sockaddr_in loopback(uint16_t port) { return { .sin_len = sizeof(sockaddr_in), .sin_family = AF_INET, .sin_port = htons(port), .sin_addr = { htonl(INADDR_LOOPBACK) }, .sin_zero = {} }; }
sockaddr_un local(const std::string & path) {
    sockaddr_un a{ .sun_len = sizeof a, .sun_family = AF_UNIX, .sun_path = {} };
    path.copy(a.sun_path, sizeof a.sun_path - 1);
    return a;
}
void send_all(int fd, std::string_view s) {
    while (!s.empty()) {
        const ssize_t n = ::send(fd, s.data(), s.size(), 0);
        if (n <= 0) return;
        s.remove_prefix(static_cast<size_t>(n));
    }
}
std::string read_all(int fd) {
    std::string out;
    char        part[4096];
    for (ssize_t n; (n = ::read(fd, part, sizeof part)) > 0;) out.append(part, static_cast<size_t>(n));
    return out;
}
enum class End : uint8_t { open, half_closed };
template <class Address> std::string talk(const Address & address, std::string_view request, End end) {
    const Fd  s(::socket(address.sin_family, SOCK_STREAM, 0));
    const int on = 1;
    ::setsockopt(s.fd, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof on);
    if (::connect(s.fd, reinterpret_cast<const sockaddr *>(&address), sizeof address) != 0) return "no connection";
    send_all(s.fd, request);
    if (end == End::half_closed) ::shutdown(s.fd, SHUT_WR);
    return read_all(s.fd);
}
std::string to_port(uint16_t port, std::string request, End end = End::open) {
    return in_thread([=] { return talk(loopback(port), request, end); });
}
std::string to_path(const std::string & path, std::string request, End end = End::open) {
    return in_thread([=] {
        const auto address = local(path);
        const Fd   s(::socket(AF_UNIX, SOCK_STREAM, 0));
        if (::connect(s.fd, reinterpret_cast<const sockaddr *>(&address), sizeof address) != 0) return std::string("no connection");
        send_all(s.fd, request);
        if (end == End::half_closed) ::shutdown(s.fd, SHUT_WR);
        return read_all(s.fd);
    });
}

// Answers one request on a new port with fixed bytes, in two parts.
struct FakeServer {
    uint16_t                 port = 0;
    std::future<std::string> request;

    FakeServer(std::string first, std::string second = {}, std::chrono::milliseconds pause = {}, bool six = false) {
        const int    family = six ? AF_INET6 : AF_INET;
        auto         listener = std::make_shared<Fd>(::socket(family, SOCK_STREAM, 0));
        sockaddr_in6 a6{ .sin6_len = sizeof a6, .sin6_family = AF_INET6, .sin6_port = 0, .sin6_flowinfo = 0, .sin6_addr = IN6ADDR_LOOPBACK_INIT, .sin6_scope_id = 0 };
        auto         a4 = loopback(0);
        const auto   a  = six ? reinterpret_cast<sockaddr *>(&a6) : reinterpret_cast<sockaddr *>(&a4);
        socklen_t    n  = six ? sizeof a6 : sizeof a4;
        CHECK(::bind(listener->fd, a, n) == 0 && ::listen(listener->fd, 4) == 0 && ::getsockname(listener->fd, a, &n) == 0);
        port    = ntohs(six ? a6.sin6_port : a4.sin_port);
        request = std::async(std::launch::async, [=] {
            const Fd  client(::accept(listener->fd, nullptr, nullptr));
            const int on = 1;
            ::setsockopt(client.fd, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof on);
            char          part[8192];
            const ssize_t got = ::read(client.fd, part, sizeof part);
            send_all(client.fd, first);
            std::this_thread::sleep_for(pause);
            send_all(client.fd, second);
            return std::string(part, static_cast<size_t>(std::max<ssize_t>(got, 0)));
        });
    }
};

using Got = std::expected<HttpReply, HttpError>;
Got get(std::string wire, size_t max = 16) {
    const FakeServer server(std::move(wire));
    return wait_for(http_request({ .port = server.port, .path = "/t", .max_reply = max, .time = 1500ms }));
}
bool is(const Got & g, int status, std::string_view body) { return g && g->status == status && g->body == body; }
bool is(const Got & g, HttpError e) { return !g && g.error() == e; }

struct Files {
    const TempFolder dir;
    SettingsStore    settings{ dir / "settings.json" };
    HistoryStore     history{ dir / "history.cexlog", dir / "recordings" };
    Commands         commands;
    std::string      run(std::string request) {
        const auto r = wait_for(commands.run(std::move(request)));
        return r ? *r : "err " + r.error().message;
    }
    Result<ControlServer> serve(const std::string & path) {
        auto server = ControlServer::open(path);
        if (server) server->serve(commands);
        return server;
    }
};

}  // namespace

// --- HTTP text ---------------------------------------------------------------------------------------------------

TEST("HTTP heads") {
    const auto head = http::parse_head("GET / HTTP/1.1\r\nHost: a\r\nX-Empty:\r\nhOsT:\t b \t");
    CHECK(head && head->line == "GET / HTTP/1.1" && head->headers.size() == 3);
    CHECK(head && head->all("host") == std::vector<std::string_view>{ "a", "b" } && head->all("x-empty") == std::vector<std::string_view>{ "" });
    for (const std::string_view bad : { std::string_view(""), std::string_view("\r\nHost: a"), std::string_view("GET / HTTP/1.1\r\nBadHeader"), std::string_view("GET / HTTP/1.1\r\n: empty"), std::string_view("GET / HTTP/1.1\r\nX: a\nb"),
                                        std::string_view("GET / HTTP/1.1\r\nX: a\rb"), std::string_view("GET / HTTP/1.1\r\nX: a\0b", 23), std::string_view("GET / HTTP/1.1\r\nX Y: a"), std::string_view("GET / HTTP/1.1\r\n X: a"),
                                        std::string_view("GET /\n HTTP/1.1") })
        CHECK(http::parse_head(bad) == std::unexpected(400));
    std::string many = "GET / HTTP/1.1";
    for (int i = 0; i < 64; ++i) many += std::format("\r\nX{}: 1", i);
    CHECK(http::parse_head(many).has_value());
    CHECK(http::parse_head(many + "\r\nX: 1") == std::unexpected(431));
}
TEST("HTTP request and status lines") {
    const auto r = http::parse_request_line("GET  /a?b=c?d   HTTP/1.0");
    CHECK(r && r->method == "GET" && r->path == "/a" && r->query == "b=c?d");
    for (const std::string line : { "", "GET", "GET /", "GET / HTTP/2.0", "GET / HTTP/1.1 extra", "GET no-slash HTTP/1.1", " GET / HTTP/1.1", "GET / HTTP/1.1 ", "GET\t/ HTTP/1.1", "G\x80T / HTTP/1.1", "ABCDEFGHIJKLMNOPQ / HTTP/1.1" })
        CHECK(!http::parse_request_line(line));
    CHECK(http::parse_request_line("GET /" + std::string(2047, 'a') + " HTTP/1.1") && !http::parse_request_line("GET /" + std::string(2048, 'a') + " HTTP/1.1"));
    CHECK_EQ(http::parse_status_line("HTTP/1.1 200 OK").value_or(0), 200);
    CHECK_EQ(http::parse_status_line("HTTP/1.0 599").value_or(0), 599);
    for (const std::string_view line : { "", "HTTP/1.1", "HTTP/2.0 200 OK", "HTTP/1.1 2000 OK", "HTTP/1.1 099 X", "HTTP/1.1 600 X", "HTTP/1.x 200", "HTTP/1.1  20 X", "HTTP/1.1 2x0 X", "http/1.1 200 OK" }) CHECK(!http::parse_status_line(line));
    CHECK(http::parse_chunk_size("1a;name=value") == 26 && http::parse_chunk_size("FF") == 255 && http::parse_chunk_size("0") == 0);
    for (const std::string_view line : { "", ";x", "zz", "-1", "+1", " 1", "0x10", "1 ", "fffffffffffffffff" }) CHECK(!http::parse_chunk_size(line));
}
TEST("URL queries") {
    CHECK_EQ(http::url_decode("hello%20world+x%2B%e2%82%ac"), "hello world x+€");
    for (const std::string_view odd : { "%", "%2", "%zz", "a%+1", "%ff" }) CHECK_EQ(http::url_decode(odd == "a%+1" ? "a%2" : odd), odd == "a%+1" ? "a%2" : odd);
    CHECK(http::query_value("q=a&limit=10&q=b", "q") == "a" && http::query_value("&&x&y=", "x") == "" && http::query_value("%71=1", "q") == "1" && !http::query_value("a=1", "b"));
}

// --- Control socket ------------------------------------------------------------------------------------------------

TEST("a table of commands") {
    Files f;
    f.commands.on("window|view", [](std::string tab) { return Reply("tab " + tab); });
    f.commands.on("window list", [] { return Reply("all"); });
    f.commands.on("slow", [](std::string words) -> Task<Reply> {
        co_await sleep(5ms);
        co_return words.empty() ? fail("no words") : Reply("later " + words);
    });
    const std::pair<const char *, const char *> cases[] = {
        { "window", "tab " },       { " window  a b \r\n", "tab a b" }, { "view x", "tab x" }, { "window list", "all" },
        { "window lists", "tab lists" }, { "slow", "err no words" },    { "slow a", "later a" },
    };
    for (const auto & [request, reply] : cases) CHECK_EQ(f.run(request), reply);
    // A command without words is not a command with words.
    for (const char * request : { "", "windowx", "window list x", "WINDOW", "\n" }) CHECK(f.run(request).starts_with("err unknown command (") || f.run(request) == "tab list x");
    CHECK_EQ(f.run("nothing"), "err unknown command (slow|view|window|window list)");
}
TEST("the control socket answers one line") {
    Files      f;
    const auto path = f.dir / "ctl.sock";
    f.commands.on("say", [](std::string words) { return Reply(words); });
    f.commands.on("bad", [] { return Reply(fail("invalid id")); });
    f.commands.on("long", [] { return Reply(std::string(3'000'000, 'x')); });
    const auto server = f.serve(path);
    CHECK(server.has_value());
    struct stat st{};
    CHECK(::lstat(path.c_str(), &st) == 0 && S_ISSOCK(st.st_mode) && (st.st_mode & 0777) == 0600);

    CHECK_EQ(to_path(path, "say hello\n"), "hello\n");
    CHECK_EQ(to_path(path, "say hello\nsay again\n"), "hello\n");  // Only the first line counts.
    CHECK_EQ(to_path(path, "say no line end", End::half_closed), "no line end\n");
    CHECK_EQ(to_path(path, "bad\n"), "err invalid id\n");
    CHECK_EQ(to_path(path, "framed say err on the side\n"), "ok\nerr on the side\n");
    CHECK_EQ(to_path(path, "framed bad\n"), "err\nerr invalid id\n");
    CHECK_EQ(to_path(path, "say " + std::string(4091, 'a') + "\n"), std::string(4091, 'a') + "\n");
    CHECK_EQ(to_path(path, "say " + std::string(4092, 'a') + "\n"), "err request too long\n");
    CHECK_EQ(to_path(path, std::string(100'000, 'a')), "err request too long\n");
    CHECK(to_path(path, "say \xff\n").starts_with("err unknown command ("));
    CHECK_EQ(to_path(path, "", End::half_closed), "");
    CHECK_EQ(to_path(path, "long\n").size(), 3'000'001u);

    const Answer yes = in_thread([&] { return ask_app(path, "say hi", 2s); }), no = in_thread([&] { return ask_app(path, "bad", 2s); });
    CHECK(yes.kind == Answer::ok && yes.text == "hi\n" && no.kind == Answer::error && no.text == "invalid id\n");
    CHECK(ask_app(f.dir / "nobody", "say hi", 2s).kind == Answer::no_app && ask_app(std::string(200, 'x'), "say hi", 2s).kind == Answer::no_app);
}
TEST("a slow client or a late answer does not stop the others") {
    Files      f;
    const auto path = f.dir / "ctl.sock";
    f.commands.on("fast", [] { return Reply("fast"); });
    f.commands.on("slow", []() -> Task<Reply> { return [] -> Task<Reply> { co_await sleep(200ms); co_return "slow"; }(); });
    const auto server = f.serve(path);
    auto       slow   = std::async(std::launch::async, [&] { return ask_app(path, "slow", 5s); });
    const Fd   idle(::socket(AF_UNIX, SOCK_STREAM, 0));  // Connects and says nothing.
    const auto address = local(path);
    CHECK(::connect(idle.fd, reinterpret_cast<const sockaddr *>(&address), sizeof address) == 0);
    CHECK_EQ(to_path(path, "fast\n"), "fast\n");
    CHECK(slow.wait_for(0s) != std::future_status::ready);
    CHECK(in_thread([&] { return ask_app(path, "slow", 20ms); }).kind == Answer::no_answer);
    CHECK(run_until([&] { return slow.wait_for(0s) == std::future_status::ready; }));
    CHECK_EQ(slow.get().text, "slow\n");
}
TEST("a client that comes before the commands waits for them") {
    Files      f;
    const auto path   = f.dir / "ctl.sock";
    auto       server = ControlServer::open(path);
    CHECK(server.has_value());
    const Fd   early(::socket(AF_UNIX, SOCK_STREAM, 0));
    const auto address = local(path);
    CHECK(::connect(early.fd, reinterpret_cast<const sockaddr *>(&address), sizeof address) == 0);
    send_all(early.fd, "hello\n");
    pollfd answer{ early.fd, POLLIN, 0 };
    CHECK(!run_until([&] { return ::poll(&answer, 1, 0) > 0; }, 0.05));  // The main loop runs, and there is no answer yet.
    f.commands.on("hello", [] { return Reply("here"); });
    server->serve(f.commands);
    CHECK_EQ(in_thread([&] { return read_all(early.fd); }), "here\n");
}
TEST("one app owns the control socket") {
    Files      f;
    const auto path = f.dir / "ctl.sock";
    f.commands.on("settings", [] { return Reply("ok settings"); });
    {
        const auto first = f.serve(path), second = f.serve(path);
        CHECK(first && !second);
        CHECK_EQ(in_thread([&] { return ask_app(path, "settings", 2s); }).text, "ok settings\n");  // The second one leaves the socket alone.
    }
    CHECK(!file_info(path));
    {  // A crash leaves the socket.
        const Fd   dead(::socket(AF_UNIX, SOCK_STREAM, 0));
        const auto address = local(path);
        CHECK(::bind(dead.fd, reinterpret_cast<const sockaddr *>(&address), sizeof address) == 0);
    }
    CHECK(file_info(path) && ask_app(path, "settings", 2s).kind == Answer::no_app);
    CHECK(f.serve(path).has_value());
    // Another file at the path stays.
    CHECK(write_file(path, "mine").has_value());
    CHECK(!f.serve(path) && read_file(path) == "mine");
    remove_file(path);
    CHECK(!f.serve(f.dir / std::string(120, 'x')));
    {
        const auto server = f.serve(path);
        remove_file(path);
        CHECK(write_file(path, "new owner").has_value());
    }
    CHECK(read_file(path) == "new owner");
    CHECK(f.serve(f.dir / "new/folder/ctl.sock").has_value());
}

// --- Private files ---------------------------------------------------------------------------------------------------

TEST("private files refuse links") {
    const TempFolder dir;
    CHECK(make_folders(dir / "real").has_value() && ::symlink((dir / "real").c_str(), (dir / "link").c_str()) == 0);
    CHECK(write_private(dir / "real/a", "one") && write_private(dir / "real/a", "two") && read_private(dir / "real/a", 3) == "two");
    struct stat st{};
    CHECK(::stat((dir / "real/a").c_str(), &st) == 0 && (st.st_mode & 0777) == 0600);
    CHECK_EQ(list_folder(dir / "real").size(), 1u);
    CHECK(::symlink((dir / "real/a").c_str(), (dir / "real/leaf").c_str()) == 0 && ::mkfifo((dir / "real/pipe").c_str(), 0600) == 0);
    for (const char * bad : { "link/a", "real/leaf", "real", "real/", "", "none/a", "real/pipe" }) CHECK(!write_private(dir / bad, "x"));
    for (const char * bad : { "real/leaf", "real", "real/pipe", "none" }) CHECK(!read_private(dir / bad, 100));
    CHECK(!read_private(dir / "real/a", 2) && read_file(dir / "real/a") == "two");
    CHECK(!write_private(dir / std::string("real/a\0b", 8), "x"));
}

// --- Local API ---------------------------------------------------------------------------------------------------------

TEST("the local API refuses everything that is not exact") {
    Files      f;
    const auto info = f.dir / "local-api.json";
    int        requests = 0;
    auto       api      = LocalApi::start(info, [&](ApiRequest r) -> Task<ApiReply> {
        ++requests;
        co_return ApiReply{ 200, std::format("\"{} {} {} {}\"", r.method, r.path, r.query, r.body.size()) };
    });
    CHECK(api.has_value());
    struct stat st{};
    CHECK(::lstat(info.c_str(), &st) == 0 && S_ISREG(st.st_mode) && (st.st_mode & 0777) == 0600);
    const auto        j     = json::parse(*read_file(info));
    const std::string token = j->str("token"), auth = std::format("Authorization: Bearer {}\r\n", token), good = "Host: 127.0.0.1\r\n" + auth;
    CHECK(j->num("version") == 6 && j->num("port") == api->port() && j->num("pid") == ::getpid() && token.size() == 64);
    const uint16_t port = api->port();

    std::string many = "GET / HTTP/1.1\r\n";
    for (int i = 0; i < 65; ++i) many += std::format("X-H{}: 1\r\n", i);
    const std::string                        other = token.substr(0, 63) + (token[63] == 'a' ? 'b' : 'a');
    const std::pair<int, std::string> refused[] = {
        { 401, "GET /health HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n" },
        { 401, "GET /health HTTP/1.1\r\nHost: 127.0.0.1\r\nAuthorization: Bearer " + other + "\r\n\r\n" },
        { 401, "GET /health HTTP/1.1\r\nHost: 127.0.0.1\r\nAuthorization: Bearer short\r\n\r\n" },
        { 401, "GET /health HTTP/1.1\r\nHost: 127.0.0.1\r\nAuthorization: Basic " + token + "\r\n\r\n" },
        { 401, "GET /health HTTP/1.1\r\n" + good + auth + "\r\n" },
        { 403, "GET /health HTTP/1.1\r\nHost: evil.com\r\n" + auth + "\r\n" },
        { 403, "GET /health HTTP/1.1\r\nHost: 127.0.0.1.evil.com\r\n" + auth + "\r\n" },
        { 403, "GET /health HTTP/1.1\r\nHost: 127.0.0.2\r\n" + auth + "\r\n" },
        { 403, "GET /health HTTP/1.1\r\nHost: 127.0.0.1:1\r\n" + auth + "\r\n" },
        { 403, "GET /health HTTP/1.1\r\nHost: localhost:1\r\n" + auth + "\r\n" },
        { 403, "GET /health HTTP/1.1\r\nHost: [::1]:1\r\n" + auth + "\r\n" },
        { 403, "GET /health HTTP/1.1\r\nHost: [::1\r\n" + auth + "\r\n" },
        { 403, "GET /health HTTP/1.1\r\nHost: 127.0.0.1:\r\n" + auth + "\r\n" },
        { 403, "GET /health HTTP/1.1\r\nHost:\r\n" + auth + "\r\n" },
        { 400, "GET /health HTTP/1.1\r\nHost: 127.0.0.1\r\n" + good + "\r\n" },
        { 400, "\r\n\r\n" },
        { 400, "GET /health HTTP/2.0\r\n" + good + "\r\n" },
        { 400, "GET no-slash HTTP/1.1\r\n" + good + "\r\n" },
        { 400, "GET /health HTTP/1.1\r\nBadHeader\r\n\r\n" },
        { 400, "GET /health HTTP/1.1\r\nX-Bad: a\nb\r\n" + good + "\r\n" },
        { 400, "POST /x HTTP/1.1\r\n" + good + "Transfer-Encoding: chunked\r\n\r\n0\r\n\r\n" },
        { 400, "POST /x HTTP/1.1\r\n" + good + "Content-Length: 1\r\nContent-Length: 1\r\n\r\na" },
        { 400, "POST /x HTTP/1.1\r\n" + good + "Content-Length: abc\r\n\r\n" },
        { 400, "POST /x HTTP/1.1\r\n" + good + "Content-Length: -1\r\n\r\n" },
        { 400, "POST /x HTTP/1.1\r\n" + good + "Content-Length: \r\n\r\n" },
        { 400, "POST /x HTTP/1.1\r\n" + good + "Content-Length: 1\r\n\r\nab" },
        { 431, many + "\r\n" },
        { 413, "POST /x HTTP/1.1\r\n" + good + "Content-Length: 524288\r\n\r\n" },
        { 413, std::string(512 * 1024, 'A') },
    };
    for (const auto & [status, request] : refused) {
        const std::string r = to_port(port, request);
        CHECK_EQ(r.substr(0, 12), std::format("HTTP/1.1 {}", status));
        CHECK(!r.contains(token) && r.contains("Cache-Control: no-store\r\n") && r.contains("Connection: close\r\n") && r.contains("X-Content-Type-Options: nosniff\r\n") && r.ends_with("\r\n\r\n"));
    }
    CHECK(to_port(port, "GET / HTTP/1.1\r\n", End::half_closed).starts_with("HTTP/1.1 400 "));
    CHECK(to_port(port, "POST /x HTTP/1.1\r\n" + good + "Content-Length: 10\r\n\r\nhi", End::half_closed).starts_with("HTTP/1.1 400 "));
    CHECK_EQ(requests, 0);

    CHECK(to_port(port, "GET /a?q=1 HTTP/1.1\r\n" + good + "\r\n").ends_with("\r\nContent-Type: application/json\r\nContent-Length: 14\r\nCache-Control: no-store\r\nConnection: close\r\nX-Content-Type-Options: nosniff\r\n\r\n\"GET /a q=1 0\""));
    for (const std::string & host : { std::string(), std::format("Host: localhost:{}\r\n", port), std::format("Host: [::1]:{}\r\n", port), std::string("host: LOCALHOST\r\n") })
        CHECK(to_port(port, "GET /b HTTP/1.0\r\n" + host + auth + "\r\n").ends_with("\"GET /b  0\""));
    CHECK(to_port(port, "POST /c HTTP/1.1\r\n" + good + "Content-Length: 400000\r\n\r\n" + std::string(400'000, 'x')).ends_with("\"POST /c  400000\""));
    const std::string head = to_port(port, "HEAD /d HTTP/1.1\r\n" + good + "\r\n");
    CHECK(head.starts_with("HTTP/1.1 200 OK\r\n") && head.contains("Content-Length: 12\r\n") && head.ends_with("\r\n\r\n"));

    const auto t = Clock::now();
    CHECK(to_port(port, "GET /slow HTTP/1.1\r\n").starts_with("HTTP/1.1 408 "));
    CHECK(ms_since(t) > 1900 && ms_since(t) < 4000);
}
TEST("the local API file belongs to the server") {
    Files      f;
    const auto nothing = [](ApiRequest) -> Task<ApiReply> { co_return ApiReply{}; };
    const auto info    = f.dir / "api.json";
    CHECK(make_folders(f.dir / "sub") && ::symlink((f.dir / "sub").c_str(), (f.dir / "link").c_str()) == 0 && write_file(f.dir / "t", "x") && ::symlink((f.dir / "t").c_str(), (f.dir / "sym").c_str()) == 0);
    for (const char * bad : { "", "sub", "link", "sym", "link/api.json", "none/api.json" }) CHECK(!LocalApi::start(f.dir / bad, nothing));
    std::string first;
    uint16_t    port = 0;
    {
        const auto api = LocalApi::start(info, nothing);
        first          = *read_file(info);
        port           = api->port();
    }
    CHECK(!file_info(info));
    CHECK(run_until([&] { return to_port(port, "GET / HTTP/1.1\r\n\r\n") == "no connection"; }));
    {
        const auto api = LocalApi::start(info, nothing);
        CHECK(*read_file(info) != first);
        CHECK(write_file(info, "other owner").has_value());
    }
    CHECK(read_file(info) == "other owner");
}
TEST("control requests become control lines") {
    using enum ControlLine::Shape;
    const auto line = [](std::string_view body) {
        const auto l = control_line(body);
        return l ? l->line : std::format("{} {}", l.error().status, l.error().json);
    };
    const std::pair<const char *, const char *> cases[] = {
        { R"({"command":"status"})", "state --json" },
        { R"({"cmd":"start_dictation"})", "start" },
        { R"({"command":"stop_dictation","args":{}})", "stop" },
        { R"({"command":"cancel_dictation"})", "cancel" },
        { R"({"command":"settings.list"})", "settings --json" },
        { R"({"command":"models.list"})", "models" },
        { R"({"command":"history.clear"})", "clear-history" },
        { R"({"command":"meetings.status"})", "meeting status" },
        { R"({"command":"settings.get","args":{"key":"sfx_preset"}})", "get sfx_preset" },
        { R"({"command":"settings.set","args":{"key":"sfx_preset","value":"thock"}})", "set sfx_preset thock" },
        { R"({"command":"settings.set","args":{"key":"haptics","value":false}})", "set haptics false" },
        { R"({"command":"settings.set","args":{"key":"sfx_volume","value":0.5}})", "set sfx_volume 0.5" },
        { R"({"command":"settings.set","args":{"key":"hud_height","value":28}})", "set hud_height 28" },
        { R"({"command":"window.open","args":{"tab":"app-icon"}})", "window app-icon" },
        { R"({"command":"meetings.start","args":{"title":" Team Sync "}})", "meeting start Team Sync" },
        { R"({"command":"meetings.stop","args":{"id":"mtg-1"}})", "meeting stop mtg-1" },
        { R"({"command":"screenshot"})", "capture area" },
        { R"({"command":"screenshot","args":{"mode":"Full-Screen"}})", "capture screen" },
        { R"({"command":"record"})", "capture record" },
        { R"({"command":"annotate"})", "capture annotate" },
        { R"({"command":"screenshot","args":{"mode":"Annotate"}})", "capture annotate" },
        { R"({"command":"check_for_updates"})", "update-check" },
        { R"({"command":"quit"})", "quit" },
        { R"({"command":"screenshot","args":{"mode":"cancel"}})", R"(400 {"ok":false,"error":"unknown capture mode"})" },
        { R"({"command":"restart"})", R"(501 {"ok":false,"error":"restart requires external launch manager"})" },
        { R"({"command":"nothing"})", R"(404 {"ok":false,"error":"not_found"})" },
    };
    for (const auto & [body, want] : cases) CHECK_EQ(line(body), want);
    for (const char * body : { "", "[]", "7", R"({"command":"quit","args":{"x":)", R"({"command":"quit","args":[1,2]})", R"({"command":"quit"} trailing)", R"({"command":123})", R"({"command":""})", R"({"command":"quit","command":"start"})",
                               R"({"command":"quit","args":{"a":1,"a":2}})", R"({"command":"qu\u0000it"})", R"({"command":"quit","args":null})" })
        CHECK_EQ(line(body), R"(400 {"ok":false,"error":"invalid control body"})");
    for (const char * body : { R"({"command":"settings.get"})", R"({"command":"settings.get","args":{"key":"a b"}})", R"({"command":"settings.get","args":{"key":"--flag"}})", R"({"command":"settings.get","args":{"key":"a\u0000b"}})",
                               R"({"command":"settings.get","args":{"key":"sfx\r\nquit"}})", R"({"command":"settings.get","args":{"key":" "}})", R"({"command":"settings.set","args":{"key":"sfx_preset"}})",
                               R"({"command":"settings.set","args":{"key":"sfx_preset","value":null}})", R"({"command":"settings.set","args":{"key":"sfx_preset","value":["a"]}})",
                               R"({"command":"settings.set","args":{"key":"sfx_preset","value":"thock\nquit"}})", R"({"command":"screenshot","args":{"mode":"screen\rquit"}})", R"({"command":"meetings.start","args":{"title":""}})" })
        CHECK_EQ(line(body), R"(400 {"ok":false,"error":"invalid_argument"})");
}
TEST("the routes of the local API") {
    Files f;
    f.commands.on("state --json", [] { return Reply(R"({"mode":"hidden"})"); });
    f.commands.on("settings --json", [] { return Reply("{not json"); });
    f.commands.on("start", [] { return Reply("ok starting"); });
    f.commands.on("stop", [] { return Reply(fail("bad \"quote\"")); });
    f.commands.on("capture", [](std::string kind) { return Reply("ok capture=" + kind); });
    f.commands.on("get", [](std::string) { return Reply("err on the side\n"); });
    f.commands.on("update-check", [] { return Reply(fail("malformed release manifest")); });
    CHECK(f.history.add({ .created_ms = 100, .audio_bytes = 3200, .audio_ms = 1200, .asr_ms = 40, .cleanup_ms = 12, .text = "Hi.\nBye", .app = "com.example.app", .raw = "um \"hi\"", .model = "parakeet", .old_text = "Prev" }).has_value());
    CHECK(f.history.add({ .created_ms = 200, .audio_ms = 500, .asr_ms = 10, .text = "Okay.", .app = "app", .model = "m" }).has_value());
    size_t           meetings = 0;
    const ApiSources sources{ f.commands, f.history, [&](size_t limit) -> Task<std::string> { co_return meetings = limit, "[]\n"; } };
    const auto       ask = [&](std::string method, std::string path, std::string query = {}, std::string body = {}) {
        const auto r = wait_for(answer_api({ std::move(method), std::move(path), std::move(query), std::move(body) }, sources));
        return std::format("{} {}", r.status, r.json);
    };
    CHECK_EQ(ask("GET", "/health"), R"(200 {"ok":true,"version":6})");
    CHECK_EQ(ask("HEAD", "/health"), R"(200 {"ok":true,"version":6})");
    CHECK_EQ(ask("GET", "/capabilities"), "200 " + std::string(kApiCapabilities));
    for (const auto & [method, path] : { std::pair("GET", "/nothing"), std::pair("POST", "/health"), std::pair("GET", "/control"), std::pair("HEAD", "/dictations"), std::pair("GET", "/health/") })
        CHECK_EQ(ask(method, path), R"(404 {"ok":false,"error":"not_found"})");
    CHECK_EQ(ask("GET", "/dictations", "q=hi"),
             R"x(200 {"version":1,"total":2,"total_words":3,"entries":[{"id":1,"created_ms":100,"raw_text":"um \"hi\"","final_text":"Hi.\nBye","app_bundle":"com.example.app","model_name":"parakeet","duration_ms":1200,"asr_ms":40,"word_count":2,"audio_path":"","audio_bytes":3200,"prev_final_text":"Prev","cleanup_ms":12}]})x");
    CHECK(ask("GET", "/dictations", "limit=1").contains("\"id\":2,") && !ask("GET", "/dictations", "limit=1").contains("\"id\":1,") && ask("GET", "/dictations").contains("\"id\":1,"));
    const std::pair<const char *, size_t> limits[] = { { "", 50 }, { "limit=5", 5 }, { "limit=0", 50 }, { "limit=999abc", 50 }, { "limit=9999", 500 }, { "limit=99999999999999999999999", 500 }, { "limit=-1", 50 }, { "limit=%35", 5 } };
    for (const auto & [query, limit] : limits) CHECK(ask("GET", "/meetings", query) == R"(200 {"version":1,"meetings":[]})" && meetings == limit);

    const auto control = [&](std::string body) { return ask("POST", "/control", "", std::move(body)); };
    CHECK_EQ(control(R"({"command":"status"})"), R"(200 {"mode":"hidden"})");
    CHECK_EQ(control(R"({"command":"settings.list"})"), R"(200 {"ok":true,"result":"{not json"})");
    CHECK_EQ(control(R"({"command":"start_dictation"})"), R"(200 {"ok":true,"result":"ok starting"})");
    CHECK_EQ(control(R"({"command":"stop_dictation"})"), R"(400 {"ok":false,"error":"bad \"quote\""})");
    CHECK_EQ(control(R"({"command":"screenshot","args":{"mode":"win"}})"), R"(200 {"ok":true,"mode":"window"})");
    CHECK_EQ(control(R"({"command":"settings.get","args":{"key":"stop_phrase_text"}})"), R"(200 {"ok":true,"result":"err on the side"})");
    CHECK_EQ(control(R"({"command":"check_for_updates"})"), R"(422 {"ok":false,"error":"malformed release manifest"})");
    CHECK_EQ(control("\xff\xfe"), R"(400 {"ok":false,"error":"invalid utf-8"})");
    CHECK(write_file(f.dir / "history.cexlog", "damaged").has_value());
    CHECK_EQ(ask("GET", "/dictations"), R"(500 {"ok":false,"error":"database_error"})");
}

// --- HTTP client ---------------------------------------------------------------------------------------------------------

TEST("the HTTP client checks a request before it connects") {
    const HttpRequest good{ .port = 1 };
    const auto        invalid = [](HttpRequest r) { return is(wait_for(http_request(std::move(r))), HttpError::invalid); };
    const auto        with    = [&](auto member, auto value) {
        HttpRequest r = good;
        r.*member     = value;
        return r;
    };
    for (const char * host : { "", "example.com", "0.0.0.0", "127.0.0.2", "127.0.0.1.evil.com", "[::1]", "LOCALHOST", "127.0.0.1\r\n" }) CHECK(invalid(with(&HttpRequest::host, host)));
    for (const char * method : { "", "TRACE", "HEAD", "CONNECT", "OPTIONS", "get" }) CHECK(invalid(with(&HttpRequest::method, method)));
    for (const std::string & path : { std::string(), std::string("no-slash"), std::string("/a b"), std::string("/a\r\nX: 1"), std::string("/a\0b", 4), std::string("/a\tb"), "/" + std::string(4096, 'a') }) CHECK(invalid(with(&HttpRequest::path, path)));
    for (const std::string & secret : { std::string("Bearer x\r\nX: 1"), std::string("Bearer \0x", 9), std::string("Bearer \x7f"), std::string(8193, 'x') }) CHECK(invalid(with(&HttpRequest::authorization, secret)));
    CHECK(invalid(with(&HttpRequest::port, 0)) && invalid(with(&HttpRequest::port, 65'536)) && invalid(with(&HttpRequest::max_reply, 0)) && invalid(with(&HttpRequest::body, std::string((16 << 20) + 1, 'x'))));

    const Fd   closed(::socket(AF_INET, SOCK_STREAM, 0));
    auto       address = loopback(0);
    socklen_t  size    = sizeof address;
    CHECK(::bind(closed.fd, reinterpret_cast<sockaddr *>(&address), size) == 0 && ::getsockname(closed.fd, reinterpret_cast<sockaddr *>(&address), &size) == 0);
    CHECK(is(wait_for(http_request({ .port = ntohs(address.sin_port) })), HttpError::connect));
}
TEST("the HTTP client reads only clean answers") {
    const std::string ok = "HTTP/1.1 200 OK\r\n", chunked = ok + "Transfer-Encoding: chunked\r\n\r\n";
    CHECK(is(get(chunked + "0\r\n\r\n"), 200, ""));
    CHECK(is(get(chunked + "5\r\nhello\r\n0\r\n\r\n", 5), 200, "hello"));
    CHECK(is(get(ok + "Content-Length: 3\r\nContent-Length: 3\r\n\r\nabc", 3), 200, "abc"));
    CHECK(is(get("HTTP/1.0 200 OK\r\n\r\nhello", 5), 200, "hello"));
    CHECK(is(get(ok + "Content-Length: 0\r\n\r\n"), 200, ""));
    for (const int code : { 101, 204, 304 }) CHECK(is(get(std::format("HTTP/1.1 {} X\r\nContent-Length: 5\r\n\r\n", code)), code, ""));
    std::string early;
    for (int i = 0; i < 8; ++i) early += "HTTP/1.1 100 Continue\r\n\r\n";
    CHECK(is(get(early + ok + "Content-Length: 2\r\n\r\nok"), 200, "ok"));
    const std::string damaged[] = {
        early + "HTTP/1.1 100 Continue\r\n\r\n" + ok + "Content-Length: 2\r\n\r\nok",
        chunked + "5\r\nhello, world\r\n0\r\n\r\n",
        chunked + "11\r\nhello world, hello\r\n0\r\n\r\n",
        chunked + "zz\r\n\r\n",
        chunked + "2\r\nhiXX0\r\n\r\n",
        chunked + "5\r\nhi",
        chunked + "0\r\nbad\r\n\r\n",
        chunked + "ffffffffffffffff\r\nhi\r\n",
        ok + "Transfer-Encoding: gzip\r\n\r\n",
        ok + "Transfer-Encoding: chunked, gzip\r\n\r\n",
        ok + "Content-Length: 3\r\nContent-Length: 4\r\n\r\nabcd",
        ok + "Content-Length: 10\r\n\r\nabc",
        ok + "Content-Length: 17\r\n\r\n12345678901234567",
        ok + "Content-Length: -1\r\n\r\n",
        ok + "Content-Length: \r\n\r\n",
        "HTTP/1.0 200 OK\r\n\r\n12345678901234567",
        ok + "X-Pad: " + std::string(16'384, 'p') + "\r\n\r\n",
        ok + std::string("X-N: a\0b\r\n\r\n", 12),
        "HTTP/2.0 200 OK\r\n\r\n",
        "HTTP/1.1 2000 OK\r\n\r\n",
        "",
        "hello",
    };
    for (const auto & wire : damaged) CHECK(is(get(wire), HttpError::protocol));
}
TEST("the HTTP client sends, waits, and stops") {
    {
        FakeServer server("HTTP/1.1 200 OK\r\nTransfer-Encoding: CHUNKED\r\n\r\n5;ext=1\r\nhel", "lo\r\nA\r\n0123456789\r\n0\r\nX-Trail: ok\r\n\r\n", 20ms);
        CHECK(is(wait_for(http_request({ .method = "POST", .host = "localhost", .port = server.port, .path = "/a?b=c", .authorization = "Bearer abc", .body = "{}", .max_reply = 15 })), 200, "hello0123456789"));
        CHECK_EQ(server.request.get(), std::format("POST /a?b=c HTTP/1.1\r\nHost: localhost:{}\r\nAuthorization: Bearer abc\r\nContent-Type: application/json\r\nContent-Length: 2\r\nConnection: close\r\n\r\n{{}}", server.port));
    }
    {
        FakeServer server("HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nv6", "", 0ms, true);
        CHECK(is(wait_for(http_request({ .host = "::1", .port = server.port })), 200, "v6"));
        CHECK_EQ(server.request.get(), std::format("GET / HTTP/1.1\r\nHost: [::1]:{}\r\nContent-Length: 0\r\nConnection: close\r\n\r\n", server.port));
    }
    {
        const FakeServer server("", "HTTP/1.1 200 OK\r\n\r\n", 200ms);
        CHECK(is(wait_for(http_request({ .port = server.port, .time = 50ms })), HttpError::io));
    }
    {
        const FakeServer   server("", "", 200ms);
        std::stop_source   stop;
        std::optional<Got> got;
        start([](Task<Got> t, std::optional<Got> & out) -> Task<> { out = co_await std::move(t); }(http_request({ .port = server.port }, stop.get_token()), got));
        CHECK(!run_until([&] { return got.has_value(); }, 0.03));
        stop.request_stop();
        CHECK(run_until([&] { return got.has_value(); }, 0.1) && is(*got, HttpError::io));
    }
}

// --- Common commands -------------------------------------------------------------------------------------------------------

TEST("settings and history over the control socket") {
    Files f;
    add_store_commands(f.commands, f.settings, f.history);
    const auto id = f.history.add({ .created_ms = 100, .audio_ms = 60'000, .asr_ms = 40, .text = "We ship it", .app = "a", .raw = "um we ship it" });
    CHECK(f.history.add({ .created_ms = 200, .asr_ms = 7, .text = "err again", .app = "a", .old_text = "error again" }) && id == 1);
    const std::pair<const char *, const char *> cases[] = {
        { "get sfx_preset", "off" },
        { "get nothing", "" },
        { "get", "err missing key" },
        { "set sfx_preset kalimba", "ok sfx_preset=kalimba" },
        { "get sfx_preset", "kalimba" },
        { "set sfx_preset signature", "ok sfx_preset=kalimba" },
        { "set haptics off", "ok haptics=0" },
        { "set stop_phrase_text  err on the side ", "ok stop_phrase_text=err on the side" },
        { "get stop_phrase_text", "err on the side" },
        { "set scope_style amber", "ok scope_style=hex-ember" },
        { "get scope_style", "hex-ember" },
        { "set model_lang EN", "ok model_lang=en" },
        { "set model_lang en_US", "err model_lang does not accept the value \"en_US\" (expected auto or ISO language code)" },
        { "set hud_height 99", "err hud_height does not accept the value \"99\" (expected 26|28|30)" },
        { "set extra_dictation_hotkeys custom:auto:Key119  custom:F13", "ok extra_dictation_hotkeys=custom:auto:End custom:F13" },
        { "set extra_dictation_hotkeys custom:F13 custom:F13", "err custom:F13 conflicts with Extra shortcut 2" },
        { "get extra_dictation_hotkeys", "custom:auto:End custom:F13" },
        { "set", "err usage: set <key> <value>" },
        { "set haptics", "err usage: set <key> <value>" },
        { "scope silk", "ok scope=silk-braid" },
        { "motion iris", "ok motion=aperture" },
        { "height 28.9", "ok height=28" },
        { "height 99", "ok height=30" },
        { "height x", "err invalid height (expected 26|28|30)" },
        { "height 1e3", "err invalid height (expected 26|28|30)" },
        { "snippets a=>b; c=>d", "ok snippets=2" },
        { "snippets", "err usage: snippets <trigger=>text;trigger=>text> (\"get snippets\" shows them)" },
        { "snippets  ", "err usage: snippets <trigger=>text;trigger=>text> (\"get snippets\" shows them)" },
        { "get snippets", "a=>b\nc=>d" },
        { "history ship", "count=1\n#1 (40ms) We ship it\n" },
        { "history", "count=2\n#2 (7ms) err again\n#1 (40ms) We ship it\n" },
        { "stats", "dictations=2 words=5 wpm=5 saved_sec=0 audio_kb=0" },
        { "diff 1", "[-um] [-we] [+We] ship it" },
        { "diff 2", "err again" },
        { "undo 1", "err nothing to undo" },
        { "undo 2", "ok restored #2" },
        { "undo 2", "err nothing to undo" },
        { "delete 99", "err not found" },
        { "delete 2", "ok deleted #2" },
        { "delete 2", "err not found" },
        { "clear-history", "ok cleared 1" },
        { "stats", "dictations=0 words=0 wpm=0 saved_sec=0 audio_kb=0" },
    };
    for (const auto & [request, reply] : cases) CHECK_EQ(f.run(request), reply);
    for (const char * bad : { "diff bad", "diff 0", "delete -1", "undo", "delete 99999999999999999999", "delete 1 2" }) CHECK_EQ(f.run(bad), "err invalid id");
    for (const char * bad : { "snippets a", "set snippets nothing here", "set replacements x" }) CHECK(f.run(bad).starts_with("err ") && f.run("get snippets") == "a=>b\nc=>d");
    CHECK(f.run("set sfx_preset x").contains("expected off|taptic|felt|drop|whisper|soft|thock|kalimba|wood|analog|click|classic|subtle"));
    CHECK(f.run("set nothing 1").starts_with("err ") && f.run("scope x").contains("expected hex-pearl|hex-ember|ghost-matrix|silk-braid|horizon-line"));
    const auto j = json::parse(f.run("settings --json"));
    CHECK(j && j->str("scope_style") == "silk-braid" && j->num("hud_height") == 30 && !j->flag("haptics", true) && !j->find("snippets") && j->str("extra_dictation_hotkeys") == "custom:auto:End custom:F13");
    CHECK(f.run("set extra_dictation_hotkeys none") == "ok extra_dictation_hotkeys=" && f.settings->extra_dictation_hotkeys.empty());
    CHECK(f.run("set paste_last_hotkey none") == "ok paste_last_hotkey=none" && json::parse(f.run("settings --json"))->str("paste_last_hotkey") == "none");

    SettingsStore other(f.settings.path());  // `cex` changes the file, and then tells the app.
    CHECK(other.update([](Settings & s) { s.typing_wpm = 60; }).has_value());
    CHECK(f.settings->typing_wpm == 45 && f.run("reload") == "ok reload" && f.settings->typing_wpm == 60);
}
TEST("word changes") {
    CHECK_EQ(word_changes("um we ship it", "We ship it"), "[-um] [-we] [+We] ship it");
    CHECK_EQ(word_changes("", ""), "");
    CHECK_EQ(word_changes("a", ""), "[-a]");
    CHECK_EQ(word_changes("", "b"), "[+b]");
    CHECK_EQ(word_changes("a b c", "a x c d"), "a [-b] [+x] c [+d]");
    std::string words;
    for (int i = 0; i < 1000; ++i) words += "w ";
    CHECK_EQ(word_changes(words, words).size(), 128u * 2 - 1);
}
TEST("the state of the app") {
    Files f;
    add_state_commands(f.commands, f.settings, [] { return AppState{ .mode = "listening", .asr = "ready", .model = "Parakeet", .sample_rate = 16'000, .hud_visible = true, .cleanup_ready = true }; });
    CHECK_EQ(f.run("state"), "mode=listening draft_ready=false scope=hex-pearl motion=glass-sonar height=28 visible=true history_open=false asr=ready audio_sr=16000 hfp=true sfx=off media=nothing paste_last=" +
                                 f.settings->paste_last_hotkey->text() + " live_preview=false secure=false pause=running");
    CHECK_EQ(f.run("state --json"), R"({"mode":"listening","scope":"hex-pearl","motion":"glass-sonar","height_pt":28,"visible":true,"history_open":false,"asr":"ready","model":"Parakeet","audio_sr":16000,"hfp":true,"secure_input":false,"pause_state":"running","cleanup_ready":true})");
    CHECK_EQ(f.run("inspect"), f.run("state"));
    CHECK_EQ(f.run("get live_preview"), "0");  // The setting is "auto", and the app knows what this means for its model.
}
TEST("the status of the app for a person and for a script") {
    Files     f;
    AppStatus now{ .state = { .mode = "hidden", .asr = "ready", .model = "a.gguf" }, .permissions = { { "microphone", "granted" }, { "calendar", "unknown" } } };
    add_status_command(f.commands, [&] { return now; });
    const auto idle = f.run("status");
    const auto j    = json::parse(idle);
    CHECK(j && j->flag("running") && j->num("pid") == ::getpid() && j->num("memory_footprint_bytes") > 1'000'000 && !j->str("app_version").empty());
    CHECK(idle.ends_with(R"("dictation":"idle","meeting":{"state":"idle"},"model":{"name":"a.gguf","state":"ready"},"permissions":{"microphone":"granted","calendar":"unknown"},"shortcuts":"running","window_open":false})"));
    for (const auto & [mode, dictation] : { std::pair("listening", "recording"), std::pair("processing", "transcribing"), std::pair("error", "idle") }) {
        now.state.mode = mode;
        CHECK_EQ(json::parse(f.run("status"))->str("dictation"), dictation);
    }
    now = { .state = { .pause = "paused", .window_open = true }, .meeting = "recording", .meeting_id = "m1", .meeting_title = "A \"sync\"", .meeting_ms = 65'900, .permissions = {} };
    CHECK(f.run("status").ends_with(R"("meeting":{"state":"recording","id":"m1","title":"A \"sync\"","elapsed_seconds":65},"model":{"name":"","state":"loading"},"permissions":{},"shortcuts":"paused","window_open":true})"));
}
TEST("start at login") {
    Files       f;
    bool        on = false, refused = false;
    int         changes = 0;
    const auto  main    = std::this_thread::get_id();
    add_login_command(f.commands, [&] { return CHECK(std::this_thread::get_id() != main), on; },
                      [&](bool value) -> Result<> { return ++changes, refused ? Result<>(fail("macOS refused")) : (on = value, Result<>()); });
    const std::pair<const char *, const char *> cases[] = {
        { "launch-at-login", "launch-at-login=off" }, { "launch-at-login on", "launch-at-login=on" }, { "launch-at-login", "launch-at-login=on" }, { "launch-at-login off", "launch-at-login=off" },
        { "launch-at-login yes", "err usage: launch-at-login [on|off]" }, { "launch-at-login on off", "err usage: launch-at-login [on|off]" },
    };
    for (const auto & [request, reply] : cases) CHECK_EQ(f.run(request), reply);
    refused = true;
    CHECK(f.run("launch-at-login on") == "err macOS refused" && !on && changes == 3);
}
TEST("dictation over the control socket") {
    using enum DictationHooks::Phase;
    Files                 f;
    DictationHooks::Phase now      = idle;
    bool                  quitting = false, meeting = false, text = false;
    std::string           calls;
    add_dictation_commands(f.commands, { .now = [&] { return now; },
                                         .start = [&] { calls += "start ", now = recording; },
                                         .stop = [&] { calls += "stop ", now = finishing; },
                                         .cancel = [&] { calls += "cancel ", now = idle; },
                                         .quit = [&] { return calls += "quit ", quitting = now != idle, !quitting; },
                                         .quitting = [&] { return quitting; },
                                         .busy = [&] { return meeting || now != idle; },
                                         .paste_last = [&] { return calls += "paste ", text; } });
    const std::pair<const char *, const char *> cases[] = {
        { "stop", "ok idle" },      { "cancel", "ok idle" },          { "start", "ok starting" },     { "start", "ok already-active" }, { "stop", "ok stopping" },
        { "start", "ok already-active" }, { "toggle", "ok already-active" }, { "cancel", "ok cancelling" }, { "toggle", "ok starting" },      { "toggle", "ok stopping" },
        { "quit", "ok quitting-after-idle" }, { "cancel", "ok cancelling" }, { "start", "err shutting down" }, { "toggle", "err shutting down" }, { "quit", "ok quit" },
    };
    for (const auto & [request, reply] : cases) CHECK_EQ(f.run(request), reply);
    CHECK_EQ(calls, "cancel start stop cancel start stop quit cancel quit ");
    calls = {}, quitting = false;
    CHECK(f.run("paste-last") == "err there is nothing to paste" && (text = true) && f.run("paste-last") == "ok pasting" && f.run("start") == "ok starting");
    CHECK_EQ(f.run("paste-last"), "err busy: a dictation is active");  // The text of the dictation comes to the same place.
    CHECK_EQ(f.run("quit if-idle"), "err busy: a dictation, a meeting, or another recording is active");
    CHECK(f.run("cancel") == "ok cancelling" && (meeting = true) && f.run("quit if-idle").starts_with("err busy: "));
    meeting = false;
    CHECK_EQ(f.run("quit if-idle"), "ok quit");
    CHECK_EQ(calls, "paste paste start cancel quit ");
    for (const char * request : { "mode error", "level", "transcribe /a.wav" }) CHECK_EQ(f.run(request), "err unsupported in live mode (use --headless-daemon for mode/level/transcribe)");
}

}  // namespace cex
