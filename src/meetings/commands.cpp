#include "commands.hpp"

#include "../asr/piece.hpp"
#include "../base/clock.hpp"
#include "../base/files.hpp"
#include "../store/times.hpp"
#include "mcp.hpp"
#include "recording.hpp"
#include "search.hpp"

#include <algorithm>
#include <map>
#include <ranges>
#include <spawn.h>
#include <sys/wait.h>

extern char ** environ;

namespace cex {
namespace {

// The options, and the value that an option needs.
constexpr std::pair<std::string_view, std::string_view> kOptions[] = {
    { "--json", "" },     { "--md", "" },       { "--srt", "" },       { "--vtt", "" },     { "--no-fuzzy", "" },  { "--cpu", "" },     { "--no-model", "" },
    { "--limit", "N" },   { "--since", "TIME" }, { "--until", "TIME" }, { "--from", "MM:SS" }, { "--to", "MM:SS" },   { "--meeting", "ID" }, { "--system", "WAV" },
    { "--mic", "WAV" },   { "--title", "TEXT" }, { "--app", "NAME" },   { "--model", "PATH" }, { "--meetings-dir", "PATH" }, { "--export-dir", "PATH" },
};

struct Call {
    MeetingProgram                               program;
    std::map<std::string_view, std::string_view> options;
    std::vector<std::string_view>                words;
    size_t                                       limit = 20;
    std::optional<int64_t>                       from, to;
    MeetingPeriod                                period;
    std::string                                  warnings;

    [[nodiscard]] bool             has(std::string_view option) const { return options.contains(option); }
    [[nodiscard]] std::string      value(std::string_view option) const { return has(option) ? std::string(options.at(option)) : ""; }
    [[nodiscard]] std::string_view target() const { return words.empty() ? "latest" : words[0]; }
    [[nodiscard]] Result<Meeting>  meeting() const { return program.library.find(target()); }
};
using Output = Result<std::string>;

Result<> parse(Call & c, CommandWords args, bool mcp) {
    for (size_t i = 0; i < args.size(); ++i) {
        const auto name   = args[i];
        const auto option = std::ranges::find(kOptions, name, [](const auto & o) { return o.first; });
        if (mcp && name != "--meetings-dir") return fail("unknown mcp argument '{}' (expected --meetings-dir PATH)", name);
        if (option == std::end(kOptions)) {
            if (name.starts_with("--")) return fail("unknown --meetings option '{}'", name);
            c.words.push_back(name);
            continue;
        }
        if (!option->second.empty() && ++i == args.size()) return fail("{} requires {}", name, option->second);
        c.options[option->first] = option->second.empty() ? "" : args[i];
        if (name == "--md") c.options.erase("--json");
        if (name == "--limit") {
            c.limit = parse_number<size_t>(trim(args[i])).value_or(0);
            if (c.limit < 1 || c.limit > 500) return fail("--limit must be 1..500");
        }
        if (name == "--since" || name == "--until") {
            const bool end  = name == "--until";
            const auto time = parse_time(args[i], now_ms(), { .local = true, .end = end });
            if (!time) return fail("invalid {} time '{}' (for example 3d, yesterday, or 2026-12-28)", name, args[i]);
            (end ? c.period.until : c.period.since) = time;
        }
        if (name == "--from" || name == "--to") {
            const auto time = parse_meeting_time(args[i]);
            if (!time) return fail("invalid {} offset '{}'", name, args[i]);
            (name == "--from" ? c.from : c.to) = time;
        }
    }
    return {};
}

std::string line(std::string_view text) { return std::string(trim(text)) + '\n'; }

Output list(Call & c) { return meeting_list(c.program.library, c.has("--json"), c.limit, c.period); }

Output show(Call & c) {
    const auto m = c.meeting();
    if (!m) return std::unexpected(m.error());
    const auto lines = lines_between(c.program.library.lines(*m), c.from, c.to);
    if (c.has("--json")) return meeting_json(*m, lines);
    return line(c.has("--srt") ? meeting_srt(*m, lines) : c.has("--vtt") ? meeting_vtt(*m, lines) : meeting_document(*m, lines));
}

Output search(Call & c) {
    const auto meeting = c.value("--meeting");
    return search_meetings(c.program.library, { .text = c.words[0], .meeting = meeting, .fuzzy = !c.has("--no-fuzzy"), .limit = c.limit }, c.has("--json"));
}

Output prompt(Call & c) {
    return c.meeting().transform([](const Meeting & m) { return line(agent_prompt(m)); });
}

Output speaker(Call & c) {
    const auto m = c.meeting();
    if (!m) return std::unexpected(m.error());
    return c.program.library.name_speaker(m->id, c.words[1], c.words[2]).transform([&](const std::string & id) { return std::format("speaker {} updated on {}\n", id, m->id); });
}

Output rename(Call & c) {
    return c.program.library.rename(std::string(c.target()), c.words[1]).transform([](const Meeting & m) { return std::format("renamed {}: {}\n", m.id, m.title); });
}

Output remove(Call & c) {
    const auto m = c.meeting();
    if (!m) return std::unexpected(m.error());
    return c.program.library.remove(*m, c.program.trash).transform([&] { return std::format("trashed {}\n", m->id); });
}

Output import_hex(Call & c) {
    if (c.words.empty() && c.program.hex_meetings.empty()) return fail("could not locate Hex data directory; pass a meetings directory path");
    const auto folder = c.words.empty() ? c.program.hex_meetings : std::string(c.words[0]);
    if (const auto info = file_info(folder); info && !info->folder) return fail("could not read {}", folder);
    const auto copied = c.program.library.import_hex(folder);
    if (!copied) return std::unexpected(copied.error());
    for (const auto & w : copied->warnings) c.warnings += std::format("warning: {}\n", w);
    return std::format("imported={} skipped={}\n", copied->imported, copied->skipped);
}

Result<AudioReader> open_sound(const std::string & path) {
    auto file = AudioReader::open(path);
    if (!file && extension(path) == "wav") return fail("{}: {}", file_exists(path) ? "invalid or unsupported WAV format" : "failed to read WAV file", path);
    return file;
}

// The words of a part. Without a model, its times.
Result<std::string> recognize(Recognizer * model, const MeetingRecording::Part & part) {
    if (!model) return std::format("{} speech ({}-{}).", part.track == MeetingTrack::microphone ? "Local" : "Remote", meeting_time(part.start_ms), meeting_time(part.end_ms));
    const auto run = [&](std::span<const float> sound, const SpeechOptions & o) { return model->run(with_silence(sound), o, {}); };
    return transcribe_piece(*part.pcm, 0, {}, run).transform([](const Transcript & t) { return t.text; });
}

Output transcribe(Call & c, bool imported) {
    std::vector<std::pair<MeetingTrack, AudioReader>> files;
    const std::string system = imported ? std::string(c.words[0]) : c.value("--system"), microphone = imported ? "" : c.value("--mic");
    for (const auto & [track, path] : { std::pair(MeetingTrack::system, system), std::pair(MeetingTrack::microphone, microphone) }) {
        if (path.empty()) continue;
        auto file = open_sound(path);
        if (!file) return std::unexpected(file.error());
        files.emplace_back(track, std::move(*file));
    }
    std::unique_ptr<Recognizer> model;
    if (!c.has("--no-model")) {
        auto opened = c.program.open_model({ .path = c.has("--model") ? c.value("--model") : c.program.model, .gpu = !c.has("--cpu") });
        if (!opened) return fail("model load failed: {}", opened.error().message);
        model = std::move(*opened);
    }
    Meeting meeting  = new_meeting({ .title = c.value("--title"), .app = c.value("--app") });
    meeting.imported = imported;
    auto recording   = MeetingRecording::create(c.program.library.root, std::move(meeting));
    if (!recording) return std::unexpected(recording.error());
    for (auto & [track, file] : files) recording->read(track, std::move(file));
    while (const auto part = recording->next()) recording->done(recognize(model.get(), *part), c.program.settings);
    const Meeting & m = recording->publish(c.program.library, true);
    if (m.status == MeetingStatus::failed) return fail("{}", m.error);
    if (c.has("--json")) return meeting_json(m, recording->lines());
    return std::format("saved {} ({} lines, echo_suppressed={}): {}\n", m.id, recording->lines().size(), m.echoes, m.folder);
}
Output import(Call & c) { return transcribe(c, true); }
Output transcribe_tracks(Call & c) { return transcribe(c, false); }

Output mcp(Call & c) {
    serve_mcp(c.program.library);
    return "";
}

struct Subcommand {
    std::string_view name;
    Output (*run)(Call &);
    size_t           words = 0;   // That it needs,
    std::string_view usage = {};  // and the error without them.
};
constexpr Subcommand kSubcommands[] = {
    { "list", list },
    { "show", show },
    { "search", search, 1, "--meetings search requires a query string" },
    { "transcribe-tracks", transcribe_tracks },
    { "import", import, 1, "usage: --meetings import <audio> [--title T]" },
    { "import-hex", import_hex },
    { "speaker", speaker, 3, "usage: --meetings speaker <id|latest> <s1|new> <name>" },
    { "rename", rename, 2, "usage: --meetings rename <id|latest> <new-title>" },
    { "delete", remove, 1, "usage: --meetings delete <id>" },
    { "prompt", prompt },
    { "mcp", mcp },
};
std::string subcommand_names() { return join(kSubcommands | std::views::transform(&Subcommand::name), "|"); }

Result<std::unique_ptr<Recognizer>> open_with_engine(const LoadOptions & options) {
    const auto engine = EngineLibrary::load();
    return engine ? (*engine)->open(options) : std::unexpected(engine.error());
}

// The Finder can put a file back only after its own command. A program without a window cannot ask the Finder.
Result<> trash_with_command(const std::string & path) {
    const std::string absolute = real_path(path);
    char *            args[]   = { const_cast<char *>("trash"), const_cast<char *>(absolute.c_str()), nullptr };
    pid_t             pid      = 0;
    int               status   = 0;
    if (absolute.empty() || ::posix_spawn(&pid, "/usr/bin/trash", nullptr, nullptr, args, environ) != 0) return fail("cannot run /usr/bin/trash");
    while (::waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
    return WIFEXITED(status) && WEXITSTATUS(status) == 0 ? Result<>{} : fail("/usr/bin/trash failed");
}

}  // namespace

CommandResult meetings_command(MeetingProgram program, CommandWords args) {
    const auto wrong = [](std::string_view why) { return CommandResult{ 2, "", std::format("error: {}\n", why) }; };
    if (args.empty()) return { 2, "", std::format("usage: cex --meetings <{}> [options]\n", subcommand_names()) };
    if (!program.open_model) program.open_model = open_with_engine;
    if (!program.trash) program.trash = trash_with_command;

    Call c{ .program = std::move(program) };
    if (const auto ok = parse(c, args.subspan(1), args[0] == "mcp"); !ok) return wrong(ok.error().message);
    if (c.has("--meetings-dir")) c.program.library.root = c.value("--meetings-dir");
    if (c.has("--export-dir")) c.program.library.exports = c.value("--export-dir");
    c.program.library.descriptive_names = true;

    const auto command = std::ranges::find(kSubcommands, args[0], &Subcommand::name);
    if (command == std::end(kSubcommands)) return wrong(std::format("unknown --meetings subcommand '{}' (expected {})", args[0], subcommand_names()));
    if (c.words.size() < command->words) return wrong(command->usage);
    if (command->run == transcribe_tracks && !c.has("--system") && !c.has("--mic")) return wrong("--meetings transcribe-tracks requires --system WAV and/or --mic WAV");
    const auto text = command->run(c);
    return text ? CommandResult{ 0, *text, c.warnings } : CommandResult{ 1, "", c.warnings + std::format("error: {}\n", text.error().message) };
}

Result<std::string> read_meetings(const MeetingLibrary & library, std::string_view request, bool names) {
    constexpr std::string_view kJson = "--json";
    request         = trim(request);
    const auto verb = request.substr(0, request.find(' '));
    auto       rest = trim(request.substr(verb.size()));
    const bool json = rest == kJson || rest.ends_with(" --json");
    if (json) rest = trim(rest.substr(0, rest.size() - kJson.size()));
    if (verb == "list" && rest.empty()) return meeting_list(library, json, 50);
    if (verb == "search") return rest.empty() ? fail("missing search query") : Output(search_meetings(library, { .text = rest }, json));
    if (verb != "show") return fail("usage: meeting [status|start [TITLE]|stop [ID]|list|show [ID]|search QUERY] [--json]");
    return library.find(rest).transform([&](const Meeting & m) { return json ? meeting_json(m, library.lines(m)) : meeting_document(m, library.lines(m), names); });
}

std::string meeting_list(const MeetingLibrary & library, bool json, size_t limit, const MeetingPeriod & period) {
    const auto    now = now_ms();
    auto          all = library.list();
    std::string   out;
    json::Writer  w;
    std::erase_if(all, [&](const Meeting & m) { return (period.until && m.created_at_ms >= *period.until) || (period.since && m.created_at_ms + m.length_ms(now) < *period.since); });
    w.open('[');
    for (const Meeting & m : all | std::views::take(limit)) {
        if (json) {
            w.open()("id", m.id)("title", m.shown_title())("status", name_of(m.status))("in_progress", m.in_progress)("created_at_ms", m.created_at_ms)("duration_ms", m.length_ms(now));
            if (!m.app.empty()) w("app", m.app);
            w("transcript_source", name_of(m.transcript))("lines", library.lines(m).size()).close();
        } else {
            const auto status = m.in_progress ? " [recording]" : m.status == MeetingStatus::complete ? "" : std::format(" [{}]", name_of(m.status));
            out += std::format("{}  {} {} ({}){}{} — {}\n", m.id, day_label(m, now), clock_label(m.created_at_ms, m.utc_offset()), meeting_time(m.length_ms(now)),
                               m.app.empty() ? "" : " · " + m.app, status, m.shown_title());
        }
    }
    return json ? w.close().text() + '\n' : out.empty() ? "No recorded meetings.\n" : out;
}

std::string meeting_json(const Meeting & m, std::span<const MeetingLine> lines) {
    json::Writer w;
    w.open()("id", m.id)("title", m.shown_title())("status", name_of(m.status))("source", name_of(m.transcript))("created_at_ms", m.created_at_ms);
    if (m.duration_ms) w("duration_ms", *m.duration_ms);
    if (!m.app.empty()) w("app", m.app);
    if (const auto summary = m.notes ? trim(m.notes->summary) : ""; !summary.empty()) w("summary", summary);
    w.open("turns", '[');
    for (const auto & t : meeting_turns(m, lines)) w.open()("speaker", t.label)("source", name_of(t.track))("start_ms", t.start_ms)("end_ms", t.end_ms)("text", t.text).close();
    return w.close().close().text() + '\n';
}

std::string search_meetings(const MeetingLibrary & library, const MeetingQuery & query, bool json) {
    MeetingIndex index;
    for (const Meeting & m : library.list())
        if (m.id.starts_with(query.meeting)) index.add(m, library.lines(m));
    std::string  out;
    json::Writer w;
    w.open('[');
    for (const auto & h : index.search(query.text, query.fuzzy, query.limit)) {
        w.open()("meeting_id", h.meeting_id)("title", h.title)("speaker", h.speaker)("start_ms", h.start_ms)("end_ms", h.end_ms)("score_x1000", h.score)("snippet", h.snippet).close();
        out += std::format("{} [{}] {} — {}: {}\n", h.meeting_id, meeting_time(h.start_ms), h.title, h.speaker, h.snippet);
    }
    return json ? w.close().text() + '\n' : out.empty() ? "No matching meeting passages.\n" : out;
}

}  // namespace cex
