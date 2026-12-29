#include "opencode.hpp"

#include "../base/paths.hpp"
#include "../net/private_file.hpp"

#include <algorithm>
#include <cerrno>
#include <csignal>
#include <ranges>

namespace cex::router {
namespace {

constexpr size_t kMaxSessions = 500;

std::string base64(std::string_view data) {
    constexpr std::string_view kDigits = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string                out;
    out.reserve((data.size() + 2) / 3 * 4);
    for (size_t i = 0; i < data.size(); i += 3) {
        const std::string_view part = data.substr(i, 3);
        uint32_t               bits = 0;
        for (size_t k = 0; k < 3; ++k) bits = bits << 8 | (k < part.size() ? static_cast<uint8_t>(part[k]) : 0u);
        for (size_t k = 0; k < 4; ++k) out += k <= part.size() ? kDigits[bits >> (18 - 6 * k) & 63] : '=';
    }
    return out;
}

// The bytes know the format better than the name.
std::string_view mime_type(std::string_view image, std::string_view name) {
    if (image.starts_with("\x89PNG\r\n\x1a\n")) return "image/png";
    if (image.starts_with("\xff\xd8\xff")) return "image/jpeg";
    if (image.starts_with("RIFF") && image.substr(std::min<size_t>(8, image.size())).starts_with("WEBP")) return "image/webp";
    if (image.starts_with("GIF87a") || image.starts_with("GIF89a")) return "image/gif";
    const std::string type = extension(name);
    return type == "png" ? "image/png" : type == "jpg" || type == "jpeg" ? "image/jpeg" : type == "webp" ? "image/webp" : type == "gif" ? "image/gif" : "application/octet-stream";
}

std::string inline_summary(std::string_view summary) {
    std::vector<std::string_view> lines    = split(summary, '\n');
    const auto                    preamble = lines | std::views::take_while([](std::string_view l) {
        l = trim(l);
        return !l.starts_with("- #") && !l.starts_with("“") && !l.starts_with("· ");
    });
    for (std::string_view & line : preamble)
        if (trim(line).starts_with("Open ") && trim(line).ends_with(kLookAtImages)) line = "Open frames/frame-NN.png only if a mark is illegible.";
    return join(lines, "\n");
}

}  // namespace

std::optional<Endpoint> parse_service(std::string_view text) {
    const auto json = json::parse(text);
    if (!json) return {};
    const std::string full = lower_ascii(trim(json->str("url"))), password = json->str("password");
    std::string_view  url  = full;
    if (url.ends_with('/')) url.remove_suffix(1);
    for (const auto & [prefix, host] : { std::pair("http://127.0.0.1:", "127.0.0.1"), std::pair("http://localhost:", "localhost"), std::pair("http://[::1]:", "::1") })
        if (url.starts_with(prefix))
            if (const auto port = parse_number<uint16_t>(url.substr(std::string_view(prefix).size())); port && *port > 0)
                return Endpoint{ host, *port, password.empty() ? "" : "Basic " + base64("opencode:" + password) };
    return {};
}

Endpoint find_endpoint() {
    const std::string state  = environment("XDG_STATE_HOME");
    const std::string folder = (state.starts_with('/') ? state : home_path(".local/state")) + "/opencode";
    std::vector<std::string> names{ "service.json" };
    for (const FileInfo & f : list_folder(folder))
        if (f.name.starts_with("service-") && f.name.ends_with(".json")) names.push_back(f.name);
    for (const std::string & name : names) {
        const auto text = read_private(folder + "/" + name, 16'384);
        const auto json = text ? json::parse(*text) : std::nullopt;
        // The file of a server that crashed stays there, so its process must exist. A file can have no number of a process.
        const auto pid = static_cast<pid_t>(json ? json->num("pid") : 0);
        if (json && (!json->find("pid") || !json->find("pid")->number() || (pid > 0 && (::kill(pid, 0) == 0 || errno == EPERM)))) return parse_service(*text).value_or(Endpoint{});
    }
    return {};
}

std::string prompt_body(const Parcel & p, Delivery delivery) {
    const bool        image    = !p.sheet.empty() && !p.sheet_name.empty();
    const std::string summary  = image ? inline_summary(trim(p.summary)) : std::string(trim(p.summary));
    const std::string attached = image ? std::format("Attached: {} (every keyframe in order). Keyframes are in frames/ in that folder if you need a closer look.", p.sheet_name) : "No images.";
    json::Writer      w;
    w.open()("text", std::format("{}\n\n{}\nRecorded at {}.\nThis capture is {} ms long.", summary, attached, p.dir, p.duration_ms)).open("files", '[');
    if (image) {
        const std::string_view mime = mime_type(p.sheet, p.sheet_name);
        w.open().raw("uri", std::format("\"data:{};base64,{}\"", mime, base64(p.sheet)));
        w("name", p.sheet_name)("mime", mime)("description", "Hex contact sheet: the capture's keyframes in order").close();
    }
    return w.close()("delivery", name_of(delivery)).close().text();
}

std::vector<Session> parse_sessions(std::string_view text) {
    std::vector<Session> out;
    const auto           json = json::parse(text);
    if (!json) return out;
    static const json::Value kNone;
    const auto               member = [](const json::Value & v, std::string_view key) -> const json::Value & { return v.find(key) ? *v.find(key) : kNone; };
    for (const json::Value & s : json->array() ? *json->array() : json->list("data")) {
        const json::Value & time = member(s, "time");
        if (s.str("id").empty() || !s.str("parentID").empty() || time.num("archived") > 0) continue;
        if (out.size() == kMaxSessions) break;
        const std::string place = member(s, "location").str("directory");
        const bool        busy  = time.num("busy") > 0 && time.num("busy") > time.num("idle");
        out.push_back({ s.str("id"), s.str("title"), place.empty() ? s.str("directory") : place, std::max<int64_t>(time.num("updated"), 0), busy });
    }
    return out;
}
bool parse_alive(std::string_view text) {
    const auto json = json::parse(text);
    return json && (json->flag("ok") || (!json->str("version").empty() && json->num("pid") > 0));
}
std::string parse_message_id(std::string_view text) {
    const auto json = json::parse(text);
    if (!json) return {};
    const auto  id   = [](const json::Value & v) { return v.str("id").starts_with("msg_") && safe_session_id(v.str("id")) ? v.str("id") : std::string(); };
    const auto  data = json->find("data");
    std::string out  = data ? id(*data) : "";
    return out.empty() ? id(*json) : out;
}
bool safe_session_id(std::string_view id) {
    return !id.empty() && id.size() <= 128 && std::ranges::all_of(id, [](char c) { return is_alnum(c) || c == '_' || c == '-'; });
}

Task<HttpReply> call(Endpoint server, std::string method, std::string path, std::string body, std::chrono::milliseconds time) {
    auto reply = co_await http_request({ .method = std::move(method), .host = server.host, .port = server.port, .path = std::move(path), .authorization = server.authorization,
                                         .body = std::move(body), .max_reply = 4 << 20, .time = time });
    co_return reply ? std::move(*reply) : HttpReply{};
}
Task<bool> alive(Endpoint server) {
    const HttpReply r = co_await call(server, "GET", "/api/info");
    co_return good(r.status) && parse_alive(r.body);
}
Task<std::optional<std::vector<Session>>> fetch_sessions(Endpoint server) {
    const HttpReply r = co_await call(server, "GET", "/api/session?parentID=null&limit=500&archived=false", {}, 4s);
    if (!good(r.status)) co_return std::nullopt;
    co_await background();  // The list can have some megabytes.
    auto sessions = parse_sessions(r.body);
    co_await main_thread();
    co_return sessions;
}

}  // namespace cex::router
