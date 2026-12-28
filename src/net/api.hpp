// The routes of the local HTTP API. `cex api` prints the same JSON without a server.
//
//   GET  /health, /capabilities
//   GET  /dictations?q=TEXT&limit=N      The newest dictations. `limit` is at most 500.
//   GET  /meetings?limit=N
//   POST /control                        {"command":"settings.set","args":{"key":"haptics","value":false}}
//
// A control command is one of a fixed list, and it runs a command of the control socket.
#pragma once
#include "../store/history.hpp"
#include "control.hpp"
#include "local_api.hpp"

namespace cex {

inline constexpr size_t           kApiLimit = 50, kApiMaxLimit = 500;
inline constexpr std::string_view kApiCapabilities =
    R"({"version":6,"features":["dictation","meetings","mcp","screenshots","screen_recording","ocr","annotations","router","paste_picker","modes","history_v1"]})";

struct ApiSources {
    const Commands &                    commands;
    const HistoryStore &                history;
    Fn<Task<std::string>(size_t limit)> meetings;  // The JSON list of the newest meetings.
};
// `sources` must live until the reply, so a temporary object is an error.
Task<ApiReply> answer_api(ApiRequest request, const ApiSources & sources);
Task<ApiReply> answer_api(ApiRequest request, const ApiSources && sources) = delete;

// The JSON for /dictations and for /meetings.
Result<std::string> dictations_json(const HistoryStore & history, std::string_view query, size_t limit);
std::string         meetings_json(std::string_view list);

// What a control request asks from the control socket: "set haptics 0". The error is the reply for the client.
struct ControlLine {
    enum Shape : uint8_t { text, json, capture };
    std::string line;
    Shape       shape  = text;  // How the answer of the command looks.
    int         failed = 400;   // The status if the command fails.
};
std::expected<ControlLine, ApiReply> control_line(std::string_view body);

}  // namespace cex
