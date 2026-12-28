#include "mcp.hpp"

#include "../base/clock.hpp"
#include "../base/version.hpp"
#include "search.hpp"

#include <algorithm>
#include <cerrno>
#include <ranges>
#include <unistd.h>

namespace cex {
namespace {

constexpr size_t           kMaxLine = 1 << 20;
constexpr std::string_view kScheme  = "hex-meeting://";  // The same as in Hex, for the settings of the agents.

struct Call {
    const MeetingLibrary & library;
    const json::Value &    args;
    int64_t                now;
};
using Text = Result<std::string>;  // For the agent, as an answer or as an error.

// --- Arguments ----------------------------------------------------------------------------------------------

// Agents write a number as 5 or as "5".
std::optional<std::string> argument(const Call & c, std::string_view name) {
    const auto * v = c.args.find(name);
    if (v && v->string()) return std::string(trim(*v->string()));
    if (v && v->number()) return std::format("{}", *v->number());
    return {};
}

int64_t number(const Call & c, std::string_view name, int64_t fallback, int64_t low, int64_t high) {
    const auto v = parse_number<uint32_t>(argument(c, name).value_or(""));
    return std::clamp(v ? int64_t{ *v } : fallback, low, high);
}

Text needed(const Call & c, std::string_view name) {
    const auto * v = c.args.find(name);
    return v && v->string() ? Text(trim(*v->string())) : fail("Missing required argument: {}", name);
}

struct Scanner {
    std::string_view rest;
    bool             ok = true;

    bool eat(std::string_view any) {
        if (rest.empty() || !any.contains(rest[0])) return false;
        return rest.remove_prefix(1), true;
    }
    int number(size_t digits, uint32_t max) {
        const auto v = parse_number<uint32_t>(rest.substr(0, digits));
        ok           = ok && rest.size() >= digits && v && *v <= max;
        if (!ok) return 0;
        return rest.remove_prefix(digits), static_cast<int>(*v);
    }
};

// "2026-12-28", "2026-12-28T15:04:05Z", or "2026-12-28 15:04+01:00". Without an offset, the time is in UTC.
std::optional<int64_t> parse_iso_time(std::string_view text, bool end_of_day) {
    using namespace std::chrono;
    Scanner   s{ text };
    const int y = s.number(4, 9999);
    s.ok        = s.ok && s.eat("-");
    const int m = s.number(2, 12);
    s.ok        = s.ok && s.eat("-");
    const int d = s.number(2, 31);
    seconds   time{}, offset{};
    if (s.eat("tT ")) {
        time += hours{ s.number(2, 23) };
        s.ok = s.ok && s.eat(":");
        time += minutes{ s.number(2, 59) };
        if (s.eat(":")) time += seconds{ s.number(2, 59) };
        if (s.eat(".")) while (s.eat("0123456789")) {}
    } else if (end_of_day) {
        time += days{ 1 };
    }
    const int sign = s.rest.starts_with('-') ? -1 : 1;
    if (s.eat("+-")) {
        offset += sign * hours{ s.number(2, 23) };
        (void) s.eat(":");
        offset += sign * minutes{ s.number(2, 59) };
    } else {
        (void) s.eat("zZ");
    }
    const year_month_day date{ year{ y }, month{ static_cast<unsigned>(m) }, day{ static_cast<unsigned>(d) } };
    if (!s.ok || !s.rest.empty() || !date.ok()) return {};
    const int64_t total = seconds{ sys_days{ date }.time_since_epoch() + time - offset }.count();
    return total >= 0 ? std::optional(total * 1000) : std::nullopt;
}

// Also "now", "today", "3d" (before now), and seconds or milliseconds since 1970.
std::optional<int64_t> parse_time(std::string_view text, int64_t now, bool end_of_day) {
    constexpr int64_t kDay = 86'400'000;
    const auto        low  = lower(text);
    if (low == "now") return now;
    if (low == "today" || low == "yesterday") return (now / kDay + end_of_day - (low == "yesterday")) * kDay;
    if (const auto v = parse_number<uint64_t>(text); v && text.size() >= 10) return static_cast<int64_t>(std::min<uint64_t>(text.size() == 10 ? *v * 1000 : *v, kMaxTime));
    for (const auto & [unit, ms] : { std::pair('m', 60'000), std::pair('h', 3'600'000), std::pair('d', static_cast<int>(kDay)), std::pair('w', static_cast<int>(7 * kDay)) })
        if (low.ends_with(unit)) {
            const auto n = parse_number<uint32_t>(trim(std::string_view(low).substr(0, low.size() - 1)));
            return n && *n <= 1'000'000 ? std::optional(std::max<int64_t>(0, now - int64_t{ *n } * ms)) : std::nullopt;
        }
    return parse_iso_time(text, end_of_day);
}

// The times "since" and "until" of a request.
struct Period {
    std::optional<int64_t> since, until;
    bool                   running;  // Also a meeting that is not finished.
};
Result<Period> period(const Call & c) {
    Period out{ .running = c.args.flag("include_in_progress", true) };
    for (const auto & [name, time] : { std::pair("since", &out.since), std::pair("until", &out.until) }) {
        const auto * v = c.args.find(name);
        if (!v || std::holds_alternative<std::nullptr_t>(v->v)) continue;
        if (!v->string()) return fail("Expected a string for \"{}\".", name);
        const auto text = trim(*v->string());
        if (text.empty()) continue;
        *time = parse_time(text, c.now, time == &out.until);
        if (!*time) return fail("Could not read the time \"{}\".", text);
    }
    if (out.since && out.until && *out.since >= *out.until) return fail("since must be earlier than until");
    return out;
}

// A position in a meeting: "1:05", 65, "65s", or "1.5h".
Result<std::optional<int64_t>> offset(const Call & c, std::string_view name) {
    const auto * v = c.args.find(name);
    if (!v) return std::nullopt;
    const auto written = v->boolean() ? std::optional<std::string>(*v->boolean() ? "true" : "false") : argument(c, name);
    if (!written) return fail("Could not read the offset.");
    std::string_view text = *written;
    if (text.contains(':')) {
        if (const auto ms = parse_meeting_time(text)) return ms;
    } else if (!text.empty()) {
        const char   last = lower_ascii(text.back());
        const double unit = last == 'h' ? 3'600'000 : last == 'm' ? 60'000 : 1000;
        if (std::string_view("smh").contains(last)) text.remove_suffix(1);
        if (const auto x = parse_double(text); x && is_digit(text[0]) && *x <= 1e9) return static_cast<int64_t>(*x * unit + 1e-6);
    }
    return fail("Could not read the offset \"{}\"; use mm:ss, h:mm:ss, or seconds.", *written);
}

// --- Tools --------------------------------------------------------------------------------------------------

int64_t last_end(std::span<const MeetingLine> lines) { return lines.empty() ? 0 : std::ranges::max(lines, {}, &MeetingLine::end_ms).end_ms; }

int64_t duration(const Meeting & m, const Call & c) {
    if (m.in_progress) return std::max<int64_t>(0, c.now - m.created_at_ms);
    if (m.duration_ms) return *m.duration_ms;
    if (m.ended_at_ms && *m.ended_at_ms > m.created_at_ms) return *m.ended_at_ms - m.created_at_ms;
    return last_end(c.library.lines(m));
}

bool in(const Period & p, const Meeting & m, const Call & c) {
    return (p.running || !m.in_progress) && (!p.since || m.created_at_ms + duration(m, c) >= *p.since) && (!p.until || m.created_at_ms < *p.until);
}

std::string date(const Meeting & m) { return date_label(m.created_at_ms, m.utc_offset()); }

std::string facts(const Meeting & m, const Call & c) {
    constexpr std::string_view kTranscripts[] = { "no transcript", "rolling transcript", "final transcript" };
    return std::format("{} {} · {} · {}{} · {}", date(m), clock_label(m.created_at_ms, m.utc_offset()), meeting_time(duration(m, c)), name_of(m.status), m.in_progress ? " (in progress)" : "",
                       kTranscripts[std::to_underlying(m.transcript)]);
}

Text list_meetings(const Call & c) {
    const auto when = period(c);
    if (!when) return std::unexpected(when.error());
    const auto words = lower(argument(c, "query").value_or(""));
    auto       found = c.library.list();
    std::erase_if(found, [&](const Meeting & m) {
        const auto text = lower(std::format("{} {} {} {}", m.shown_title(), m.title, m.app, m.id));
        return !in(*when, m, c) || !std::ranges::all_of(split_words(words), [&](auto word) { return text.contains(word); });
    });
    if (found.empty()) return "No meetings match.\n";
    const auto  shown = std::min(found.size(), static_cast<size_t>(number(c, "limit", 20, 1, 200)));
    std::string out   = std::format("{} of {} meetings, newest first:\n", shown, found.size());
    for (const Meeting & m : found | std::views::take(shown))
        out += std::format("- {} · \"{}\" · {} ({} turns) · participants: {} · notes: {}\n", m.id, m.shown_title(), facts(m, c), meeting_turns(m, c.library.lines(m)).size(),
                           m.imported ? "Speaker" : "You, Them", m.notes ? "yes" : "no");
    return out;
}

// Marks the words of the query.
std::string highlight(std::string_view text, std::string_view query) {
    const auto  plain = replace_all(query, "\"", " ");
    const auto  words = split_words(plain);
    std::string out;
    while (!text.empty()) {
        size_t longest = 0, next = 0;
        for (const auto word : words)
            if (word.size() > longest && starts_ascii(text, word) && cut(text, word.size()).size() == word.size()) longest = word.size();
        if (!longest) next_char(text, next);
        out += longest ? std::format("**{}**", text.substr(0, longest)) : text.substr(0, next);
        text.remove_prefix(std::max(longest, next));
    }
    return out;
}

Text search_transcripts(const Call & c) {
    const auto query = needed(c, "query");
    if (!query) return query;
    if (query->empty()) return fail("The search query has no words.");
    const auto when = period(c);
    if (!when) return std::unexpected(when.error());
    const bool   fuzzy = c.args.flag("fuzzy", true);
    MeetingIndex index;
    size_t       meetings = 0;
    const auto   add      = [&](const Meeting & m) {
        if (in(*when, m, c)) index.add(m, c.library.lines(m)), ++meetings;
    };
    if (const auto id = argument(c, "meeting_id").value_or(""); !id.empty()) {
        const auto m = c.library.find(id);
        if (!m) return std::unexpected(m.error());
        add(*m);
    } else {
        std::ranges::for_each(c.library.list(), add);
    }

    const auto  hits = index.search(*query, fuzzy, static_cast<size_t>(number(c, "limit", 10, 1, 50)));
    std::string out  = std::format("{} matching passages for \"{}\" in {} meetings ({}).\n", hits.size(), *query, meetings,
                                   fuzzy ? "stemmed, fuzzy; quote words for exact phrases" : "stemmed, exact");
    if (hits.empty()) return out + "Try fewer or different words, fuzzy=true, or a wider since/until.\n";
    for (const auto & [i, h] : std::views::zip(std::views::iota(1), hits))
        out += std::format("[{}] {} \"{}\" · {} · {} · score {}\n    hit: {}\n", i, h.meeting_id, h.title, meeting_time(h.start_ms), h.speaker, h.score, highlight(h.snippet, *query));
    return out + "\nRead around a hit with get_transcript(meeting_id, start=\"mm:ss\" a minute before).\n";
}

// Two names for one argument, because agents use both.
Result<std::optional<int64_t>> one_offset(const Call & c, std::string_view name, std::string_view other) {
    const auto a = offset(c, name), b = offset(c, other);
    if (!a || !b) return a ? b : a;
    if (*a && *b) return fail("Give either {} or {}, not both.", name, other);
    return *a ? a : b;
}

Text get_transcript(const Call & c) {
    const auto id = needed(c, "meeting_id");
    if (!id) return id;
    const auto from = one_offset(c, "start", "from"), to = one_offset(c, "end", "to");
    if (!from || !to) return std::unexpected((from ? to : from).error());
    if (const auto begin = from->value_or(0); *to && begin >= **to) return fail("The range start {} must be earlier than its end {}.", meeting_time(begin), meeting_time(**to));

    using Names = std::initializer_list<std::string_view>;
    const auto who  = lower(argument(c, "speaker").value_or(""));
    const auto is   = [&](Names names) { return std::ranges::contains(names, who); };
    const bool me   = is({ "you", "me", "microphone", "mic", "local" }), them = is({ "them", "others", "other", "remote", "system", "computer" });
    if (!me && !them && !is({ "", "all", "both", "any" })) return fail("Unknown speaker \"{}\"; use \"you\", \"them\", or \"all\".", who);
    const auto max_chars = static_cast<size_t>(number(c, "max_chars", 20'000, 1, UINT32_MAX));
    const auto cursor    = argument(c, "cursor").value_or(""), first = cursor.empty() ? "0" : cursor;
    if (!parse_number<uint32_t>(first)) return fail("Invalid cursor; pass next_cursor from the previous call.");

    const auto m = c.library.find(*id);
    if (!m) return std::unexpected(m.error());
    const auto all = c.library.lines(*m);
    if (const auto end = std::max(duration(*m, c), last_end(all)); from->value_or(0) > 0 && **from >= end)
        return fail("The range starts at {}, after the meeting's end at {}{}.", meeting_time(**from), meeting_time(end), m->in_progress ? " so far" : "");
    auto lines = lines_between(all, *from, *to);
    if (me || them) std::erase_if(lines, [&](const MeetingLine & l) { return (l.track == MeetingTrack::microphone) != me; });

    std::string out = std::format("{} \"{}\" · {}\n", m->id, m->shown_title(), facts(*m, c));
    if (m->in_progress) out += "Still being recorded: this is a provisional transcript and will change.\n";
    if (lines.empty()) return out + "No transcript entries in this range.\n";
    const auto   turns = meeting_turns(*m, lines);
    const size_t begin = *parse_number<uint32_t>(first);
    if (begin >= turns.size()) return out + "(end of range)\n";
    size_t end = begin;
    for (size_t used = 0; end < turns.size() && (end == begin || used + turns[end].text.size() + 24 <= max_chars); ++end) used += turns[end].text.size() + 24;
    out += std::format("Showing {}–{}{}:\n", meeting_time(turns[begin].start_ms), meeting_time(turns[end - 1].end_ms), me ? " (You only)" : them ? " (Them only)" : "");
    for (const auto & t : std::span(turns).subspan(begin, end - begin)) out += std::format("[{}] {}: {}\n", meeting_time(t.start_ms), t.label, t.text);
    return out + (end < turns.size() ? std::format("next_cursor: {} (more follows; call get_transcript again with this cursor and the same filters)\n", end) : "(end of range)\n");
}

Text get_meeting_notes(const Call & c) {
    const auto id = needed(c, "meeting_id");
    if (!id) return id;
    const auto m = c.library.find(*id);
    if (!m) return std::unexpected(m.error());
    std::string out = std::format("{} \"{}\" · {}\n", m->id, m->shown_title(), date(*m));
    if (m->notes) {
        const auto title = trim(m->notes->title), summary = trim(m->notes->summary);
        out += "Apple Intelligence title and summary for this meeting\n";
        if (!title.empty()) out += std::format("Title: {}\n", title);
        out += std::format("Summary: {}\n", summary.empty() ? "(none)" : summary);
        return out + "\nThis is only a short model-written overview and may be wrong. Read the transcript with get_transcript or search_transcripts for details, decisions, and action items.\n";
    }
    if (m->in_progress)
        return out + std::format("No notes yet: the meeting is still {}. Stored notes are shown when present; automatic note generation is not yet enabled.\n", name_of(m->status));
    out += "No Apple Intelligence notes are stored for this meeting.\n";
    if (!m->notes_error.empty()) out += std::format("Last notes attempt failed: {}\n", m->notes_error);
    return out + "This read-only server never generates notes. Use get_transcript to read the meeting.\n";
}

Text get_chapters(const Call & c) {
    const auto id = needed(c, "meeting_id");
    if (!id) return id;
    const auto m = c.library.find(*id);
    if (!m) return std::unexpected(m.error());
    std::string out = std::format("{} \"{}\" · {}\n", m->id, m->shown_title(), date(*m));
    if (m->chapters.empty())
        return out + (m->in_progress ? "No chapters yet: stored chapters are shown when present; automatic chapter generation is not yet enabled.\n"
                                     : "No chapters are stored for this meeting. This read-only reader never generates them; read the meeting with get_transcript.\n");
    out += std::format("{} chapters:\n", m->chapters.size());
    for (size_t i = 0; i < m->chapters.size(); ++i) {
        const auto & chapter = m->chapters[i];
        const auto   end     = i + 1 < m->chapters.size() ? m->chapters[i + 1].start_ms : std::max(duration(*m, c), last_end(c.library.lines(*m)));
        out += std::format("{}. {}–{} · {}\n", i + 1, meeting_time(chapter.start_ms), meeting_time(std::max(end, chapter.start_ms)), chapter.title);
        if (const auto summary = trim(chapter.summary); !summary.empty()) out += std::format("   {}\n", summary);
    }
    return out + "\nModel-written names that may be wrong. Read a chapter with get_transcript (start and end as shown).\n";
}

struct Tool {
    std::string_view name, description;
    std::string_view needed;     // The argument that must be there.
    std::string_view arguments;  // "NAME:TYPE". An `offset` is a number or a text.
    Text (*run)(const Call &);
};
constexpr Tool kTools[] = {
    { "list_meetings", "List recorded meetings, newest first: id, title, start time, duration, status, transcript kind, and whether notes exist.", "",
      "since:string until:string query:string limit:integer include_in_progress:boolean", list_meetings },
    { "search_transcripts", "Full-text search across meeting transcripts and stored notes. Returns ranked passages with meeting id, title, speaker, offset, and snippet.", "query",
      "query:string since:string until:string meeting_id:string limit:integer fuzzy:boolean include_in_progress:boolean", search_transcripts },
    { "get_transcript",
      "Read a meeting transcript as merged You/Them turns with mm:ss offsets. Optionally limit to a time range or one speaker. Long results stop at max_chars and return next_cursor.",
      "meeting_id", "meeting_id:string start:offset end:offset from:offset to:offset speaker:string max_chars:integer cursor:string", get_transcript },
    { "get_meeting_notes", "The stored title and summary for a meeting. Only a short overview; read the transcript for details. Never generates notes.", "meeting_id", "meeting_id:string",
      get_meeting_notes },
    { "get_chapters", "A meeting's chapters: the topics it moved through, each with its name, summary, and mm:ss span. Never generates chapters.", "meeting_id", "meeting_id:string",
      get_chapters },
};

// --- Protocol -----------------------------------------------------------------------------------------------

struct Refusal {
    int         code;
    std::string message;
};
using Outcome = std::expected<json::Writer, Refusal>;
std::unexpected<Refusal> refuse(int code, std::string message) { return std::unexpected(Refusal{ code, std::move(message) }); }

json::Writer list_tools() {
    json::Writer w;
    w.open().open("tools", '[');
    for (const Tool & t : kTools) {
        w.open()("name", t.name)("description", t.description).open("inputSchema")("type", "object");
        if (!t.needed.empty()) w.open("required", '[').item(t.needed).close();
        w.open("properties");
        for (const auto argument : split(t.arguments, ' ')) {
            const auto name = argument.substr(0, argument.find(':')), type = argument.substr(name.size() + 1);
            w.open(name);
            type == "offset" ? w.raw("anyOf", R"([{"type":"number"},{"type":"string"}])") : w("type", type);
            w.close();
        }
        w.close().close().open("annotations")("readOnlyHint", true)("openWorldHint", false).close().close();
    }
    return std::move(w.close().close());
}

Outcome call_tool(const json::Value & params, const MeetingLibrary & library, int64_t now) {
    static const json::Value kNoArguments{ json::Object{} };
    const auto *             name = params.find("name");
    if (!name || !name->string()) return refuse(-32602, "Invalid params: missing tool name");
    const auto * args = params.find("arguments");
    if (!args || std::holds_alternative<std::nullptr_t>(args->v)) args = &kNoArguments;
    if (!args->object()) return refuse(-32602, "Invalid params: arguments must be an object");
    const auto tool = std::ranges::find(kTools, *name->string(), &Tool::name);
    if (tool == std::end(kTools)) return refuse(-32602, "Unknown tool: " + *name->string());
    const auto   text = tool->run({ library, *args, now });
    json::Writer w;
    w.open().open("content", '[').open()("type", "text")("text", text ? *text : text.error().message).close().close();
    if (!text) w("isError", true);
    return std::move(w.close());
}

Outcome read_resource(const json::Value & params, const MeetingLibrary & library) {
    const auto * uri = params.find("uri");
    if (!uri || !uri->string()) return refuse(-32602, "Invalid params: missing uri");
    std::string_view id = *uri->string();
    if (!id.starts_with(kScheme)) return refuse(-32002, "unknown resource " + *uri->string());
    id.remove_prefix(kScheme.size());
    while (id.ends_with('/')) id.remove_suffix(1);
    if (trim(id).empty()) return refuse(-32002, "unknown resource " + *uri->string());
    const auto m = library.find(id);
    if (!m) return refuse(-32002, m.error().message);
    json::Writer w;
    w.open().open("contents", '[').open()("uri", *uri->string())("mimeType", "text/markdown")("text", meeting_document(*m, library.lines(*m))).close().close();
    return std::move(w.close());
}

Outcome run(std::string_view method, const json::Value * params, const MeetingLibrary & library, int64_t now) {
    json::Writer w;
    if (method == "ping") return std::move(w.open().close());
    if (method == "initialize") {
        const auto version = params ? params->str("protocolVersion") : "";
        w.open()("protocolVersion", version.empty() ? "2024-11-05" : version).open("capabilities").open("tools").close().open("resources").close().close();
        return std::move(w.open("serverInfo")("name", "cex-meetings")("version", kVersion)("title", "Cex Meetings").close().close());
    }
    if (method == "tools/list") return list_tools();
    if (method == "resources/list") {
        w.open().open("resources", '[');
        for (const Meeting & m : library.list())
            w.open()("uri", std::string(kScheme) + m.id)("name", m.id)("title", m.shown_title())
                ("description", "Meeting transcript and notes, started " + date(m))("mimeType", "text/markdown").close();
        return std::move(w.close().close());
    }
    if (method == "resources/templates/list") {
        w.open().open("resourceTemplates", '[').open()("uriTemplate", std::string(kScheme) + "{meeting_id}")("name", "meeting")("title", "Meeting Markdown");
        return std::move(w("description", "A meeting's metadata, stored notes, and transcript")("mimeType", "text/markdown").close().close().close());
    }
    if (method != "tools/call" && method != "resources/read") return refuse(-32601, std::format("Method not found: {}", method));
    if (!params) return refuse(-32602, "Invalid params: missing params");
    if (!params->object()) return refuse(-32602, "Invalid params: params must be an object");
    return method == "tools/call" ? call_tool(*params, library, now) : read_resource(*params, library);
}

std::string respond(const json::Value * id, const Outcome & outcome) {
    json::Writer w;
    w.open()("jsonrpc", "2.0");
    if (id && id->string()) w("id", *id->string());
    else if (id && id->number()) w("id", *id->number());
    else w("id", nullptr);
    if (outcome) w.raw("result", outcome->text());
    else w.open("error")("code", outcome.error().code)("message", outcome.error().message).close();
    return w.close().text();
}

}  // namespace

std::string McpServer::answer(std::string_view message, int64_t now) const {
    if (trim(message).empty()) return {};
    const auto root = json::parse(message);
    if (!root || !root->object()) return respond(nullptr, refuse(-32700, "Parse error"));
    const auto *id = root->find("id"), *method = root->find("method");
    if (id && (id->boolean() || id->array() || id->object())) return respond(nullptr, refuse(-32600, "Invalid Request: id must be string, number, or null"));
    if (!method) return respond(id, refuse(-32602, "Invalid params: missing method"));
    if (!method->string()) return respond(id, refuse(-32602, "Invalid params: method must be a string"));
    if (!id || method->string()->starts_with("notifications/")) return {};
    return respond(id, run(*method->string(), root->find("params"), library_, now));
}

std::string McpServer::finish_line() {
    const auto line = std::exchange(line_, {});
    std::string out;
    if (std::exchange(too_long_, false)) out = respond(nullptr, refuse(-32700, "Parse error: line too long"));
    else out = valid_utf8(line) ? answer(line, now_ms()) : respond(nullptr, refuse(-32700, "Parse error"));
    return out.empty() ? out : out + '\n';
}

std::string McpServer::feed(std::string_view bytes, bool end) {
    std::string out;
    while (!bytes.empty()) {
        const auto n    = bytes.find('\n');
        const auto part = bytes.substr(0, n);
        too_long_       = too_long_ || line_.size() + part.size() > kMaxLine;
        if (too_long_) line_.clear();
        else line_ += part;
        if (n == std::string_view::npos) break;
        out += finish_line();
        bytes.remove_prefix(n + 1);
    }
    return end && !line_.empty() ? out + finish_line() : out;
}

void serve_mcp(MeetingLibrary library, int input, int output) {
    McpServer         server(std::move(library));
    std::vector<char> buffer(1 << 16);
    for (;;) {
        const ssize_t n = ::read(input, buffer.data(), buffer.size());
        if (n < 0 && errno == EINTR) continue;
        const auto       text = server.feed({ buffer.data(), static_cast<size_t>(std::max<ssize_t>(n, 0)) }, n <= 0);
        std::string_view rest = text;
        while (!rest.empty()) {
            const ssize_t written = ::write(output, rest.data(), rest.size());
            if (written < 0 && errno != EINTR) return;  // Nobody reads the answers.
            rest.remove_prefix(static_cast<size_t>(std::max<ssize_t>(written, 0)));
        }
        if (n <= 0) return;
    }
}

}  // namespace cex
