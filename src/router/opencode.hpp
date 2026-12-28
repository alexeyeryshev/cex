// The part of the API of OpenCode that the router uses. The server runs on this Mac, and no other address is possible.
//
//     const Endpoint server = find_endpoint();
//     if (co_await alive(server)) const auto sessions = co_await fetch_sessions(server);
//     const HttpReply r = co_await call(server, "POST", "/api/session/ses_1/prompt", prompt_body(parcel, Delivery::steer));
#pragma once
#include "../base/async.hpp"
#include "../net/http_client.hpp"
#include "rules.hpp"

#include <functional>

namespace cex::router {

struct Endpoint {
    std::string host = "127.0.0.1";
    int         port = 4096;
    std::string authorization;
};
// OpenCode writes its address and its password into "~/.local/state/opencode/service.json". Without this file: the usual port.
Endpoint                find_endpoint();
std::optional<Endpoint> parse_service(std::string_view json);

// An annotation, as the router sees it.
struct Parcel {
    std::string dir, id;
    std::string summary;            // Markdown.
    std::string sheet_name, sheet;  // The contact sheet: a picture as bytes. Empty: no picture.
    int64_t     created_ms = 0, duration_ms = 0;
};
// Reads an annotation from its folder. Runs on a background thread.
using ReadParcel = std::function<Result<Parcel>(const std::string & dir)>;

inline constexpr size_t kMaxSheet = 9'000'000;
// The summary has a line that starts with "Open " and ends with this. The prompt contains the contact sheet, so it changes the line.
inline constexpr std::string_view kLookAtImages =
    " in that folder before changing anything: the marks and words only make sense on the images, which can show more than the text does.";
std::string prompt_body(const Parcel & parcel, Delivery delivery);

std::vector<Session> parse_sessions(std::string_view json);    // Skips closed sessions, and sessions of other sessions.
bool                 parse_alive(std::string_view json);
std::string          parse_message_id(std::string_view json);  // Empty if the answer has no id.
bool                 safe_session_id(std::string_view id);

constexpr bool good(int status) { return status >= 200 && status < 300; }

// Main thread only. The status 0 means that no server answered.
Task<HttpReply>                           call(Endpoint server, std::string method, std::string path, std::string body = {}, std::chrono::milliseconds time = 1500ms);
Task<bool>                                alive(Endpoint server);
Task<std::optional<std::vector<Session>>> fetch_sessions(Endpoint server);

}  // namespace cex::router
