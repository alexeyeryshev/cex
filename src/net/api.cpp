#include "api.hpp"

#include "http.hpp"

#include "../base/json.hpp"

#include <algorithm>

namespace cex {
namespace {

ApiReply failure(int status, std::string_view message) {
    json::Writer w;
    return { status, w.open()("ok", false)("error", message).close().text() };
}

// The part of "args" that a control command needs.
enum class Need : uint8_t { nothing, word, text, setting, capture };
struct Route {
    std::string_view command, line, argument = {};
    Need             need   = Need::nothing;
    ControlLine::Shape shape = ControlLine::text;
    int              failed = 400;
};
constexpr Route kRoutes[] = {
    { .command = "status", .line = "state --json", .shape = ControlLine::json },
    { .command = "start_dictation", .line = "start" },
    { .command = "stop_dictation", .line = "stop" },
    { .command = "cancel_dictation", .line = "cancel" },
    { .command = "quit", .line = "quit" },
    { .command = "settings.list", .line = "settings --json", .shape = ControlLine::json },
    { .command = "settings.get", .line = "get", .argument = "key", .need = Need::word },
    { .command = "settings.set", .line = "set", .argument = "key", .need = Need::setting },
    { .command = "window.open", .line = "window", .argument = "tab", .need = Need::word },
    { .command = "models.list", .line = "models" },
    { .command = "history.clear", .line = "clear-history" },
    { .command = "meetings.status", .line = "meeting status" },
    { .command = "meetings.start", .line = "meeting start", .argument = "title", .need = Need::text },
    { .command = "meetings.stop", .line = "meeting stop", .argument = "id", .need = Need::word },
    { .command = "screenshot", .line = "capture", .argument = "mode", .need = Need::capture, .shape = ControlLine::capture },
    { .command = "record", .line = "capture record", .shape = ControlLine::capture },
    { .command = "annotate", .line = "capture annotate", .shape = ControlLine::capture },
    { .command = "check_for_updates", .line = "update-check", .shape = ControlLine::json, .failed = 422 },
};
// The API has more names for a capture than the control socket.
constexpr std::pair<std::string_view, std::string_view> kCaptures[] = {
    { "area", "area" },         { "screenshot", "area" },    { "window", "window" }, { "win", "window" },     { "screen", "screen" },
    { "full_screen", "screen" }, { "full-screen", "screen" }, { "fullscreen", "screen" }, { "record", "record" }, { "recording", "record" },
    { "video", "record" },      { "text", "text" },          { "ocr", "text" },      { "ocr_text", "text" },  { "ocr-text", "text" },
    { "annotate", "annotate" },
};

bool has_control(std::string_view s) {
    return std::ranges::any_of(s, [](char c) { return static_cast<unsigned char>(c) < 0x20 || c == 0x7f; });
}

ApiReply wrap(const Reply & reply, const ControlLine & command) {
    if (!reply) return failure(command.failed, trim(reply.error().message).empty() ? "error" : trim(reply.error().message));
    const std::string_view text = trim(*reply);
    if (command.shape == ControlLine::json && json::parse(text)) return { 200, std::string(text) };
    json::Writer w;
    w.open()("ok", true);
    if (command.shape == ControlLine::capture) w("mode", text.substr(text.find_last_of(" =") + 1));  // "ok capture=area"
    else w("result", text);
    return { 200, w.close().text() };
}

size_t limit_of(std::string_view query) {
    const std::string      value = http::query_value(query, "limit").value_or("");
    const std::string_view text  = trim(value);
    if (text.empty() || !std::ranges::all_of(text, is_digit)) return kApiLimit;
    const size_t n = parse_number<size_t>(text).value_or(kApiMaxLimit);  // No value: more digits than a number has.
    return n ? std::min(n, kApiMaxLimit) : kApiLimit;
}

}  // namespace

std::expected<ControlLine, ApiReply> control_line(std::string_view body) {
    const std::unexpected bad_body(failure(400, "invalid control body")), bad_argument(failure(400, "invalid_argument"));
    const auto            root = json::parse_strict(body);
    if (!root || !root->object()) return bad_body;
    const json::Value * args    = root->find("args");
    const std::string   command = root->str("command", root->str("cmd"));
    if (command.empty() || has_control(command) || (args && !args->object())) return bad_body;
    if (command == "restart") return std::unexpected(failure(501, "restart requires external launch manager"));

    const auto route = std::ranges::find(kRoutes, command, &Route::command);
    if (route == std::end(kRoutes)) return std::unexpected(failure(404, "not_found"));
    ControlLine out{ std::string(route->line), route->shape, route->failed };
    if (route->need == Need::nothing) return out;

    const json::Value * argument = args ? args->find(route->argument) : nullptr;
    const std::string   raw      = argument && argument->string() ? *argument->string() : !argument && route->need == Need::capture ? "screenshot" : "";
    std::string_view    word     = trim(raw);
    if (word.empty() || has_control(raw) || (route->need != Need::text && (word.contains(' ') || word.starts_with('-')))) return bad_argument;
    if (route->need == Need::capture) {
        const auto found = std::ranges::find(kCaptures, lower_ascii(word), &std::pair<std::string_view, std::string_view>::first);
        if (found == std::end(kCaptures)) return std::unexpected(failure(400, "unknown capture mode"));
        word = found->second;
    }
    (out.line += ' ') += word;
    if (route->need != Need::setting) return out;

    const json::Value * value = args->find("value");
    if (!value || !(value->string() || value->boolean() || value->number())) return bad_argument;
    const std::string text = value->string() ? *value->string() : json::print(*value);
    if (has_control(text)) return bad_argument;
    return (out.line += ' ') += trim(text), out;
}

Result<std::string> dictations_json(const HistoryStore & history, std::string_view query, size_t limit) {
    const auto h = history.open();
    if (!h) return std::unexpected(h.error());
    json::Writer w;
    w.open()("version", 1)("total", h->totals().entries)("total_words", h->totals().words).open("entries", '[');
    for (const Entry & e : h->find(query, limit)) {
        w.open()("id", e.id)("created_ms", e.created_ms)("raw_text", e.raw.empty() ? e.text : e.raw)("final_text", e.text)("app_bundle", e.app)("model_name", e.model);
        w("duration_ms", e.audio_ms)("asr_ms", e.asr_ms)("word_count", e.words)("audio_path", history.recording(e))("audio_bytes", e.audio_bytes);
        w("prev_final_text", e.old_text)("cleanup_ms", e.cleanup_ms).close();
    }
    return w.close().close().text();
}

std::string meetings_json(std::string_view list) { return std::format(R"({{"version":1,"meetings":{}}})", trim(list)); }

Task<ApiReply> answer_api(ApiRequest r, const ApiSources & sources) {
    if (!valid_utf8(r.body)) co_return failure(400, "invalid utf-8");
    const bool get = r.method == "GET", read = get || r.method == "HEAD";
    if (read && r.path == "/health") co_return ApiReply{ 200, std::format(R"({{"ok":true,"version":{}}})", kApiVersion) };
    if (read && r.path == "/capabilities") co_return ApiReply{ 200, std::string(kApiCapabilities) };
    if (get && r.path == "/meetings") co_return ApiReply{ 200, meetings_json(co_await sources.meetings(limit_of(r.query))) };
    if (get && r.path == "/dictations") {
        const auto list = dictations_json(sources.history, http::query_value(r.query, "q").value_or(""), limit_of(r.query));
        co_return list ? ApiReply{ 200, *list } : failure(500, "database_error");
    }
    if (r.method != "POST" || r.path != "/control") co_return failure(404, "not_found");
    const auto command = control_line(r.body);
    if (!command) co_return command.error();
    co_return wrap(co_await sources.commands.run(command->line), *command);
}

}  // namespace cex
