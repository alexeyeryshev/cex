#include "control.hpp"

#include "commands.hpp"

namespace cex {
namespace {

using Reply = Result<std::string>;

std::string status(const Meeting * m, bool enabled, bool json) {
    const auto state = m ? name_of(m->status) : "idle";
    if (!json) return std::format("state={} id={} enabled={}", state, m ? m->id : "none", enabled);
    json::Writer w;
    w.open()("state", state);
    if (m) w("id", m->id);
    if (m && m->status == MeetingStatus::recording) {
        w("title", m->title)("elapsed_seconds", std::max<int64_t>(0, now_ms() - m->created_at_ms) / 1000)("started_at_ms", m->created_at_ms);
        if (!m->app.empty()) w("app", m->app);
    }
    return w.close().text();
}

Reply start(Meetings & meetings, std::string_view title) {
    const auto * m = meetings.current();
    if (m && meetings.recording()) return std::format("ok Already recording \"{}\"", m->title);
    if (m) return fail("busy: the last meeting is still transcribing; try again when it finishes");
    return meetings.start({ .title = std::string(title) }).transform([](const std::string & id) { return "ok recording id=" + id; });
}

Reply stop(Meetings & meetings, std::string_view id) {
    const auto * m = meetings.current();
    if (!m) return "ok No meeting is recording";
    if (!meetings.recording()) return "ok The meeting is already transcribing";
    if (!id.empty() && id != m->id) return fail("mismatch: the meeting recording is {}, not {}", m->id, id);
    return meetings.stop().transform([&](const std::string & stopped) { return std::format("ok stopped id={} state={}", stopped, name_of(MeetingStatus::transcribing)); });
}

Reply read(const MeetingLibrary & library, std::string_view verb, std::string_view words, bool json, bool names) {
    if (verb == "list") return meeting_list(library, json, 50);
    if (verb == "search") return words.empty() ? fail("missing search query") : Reply(search_meetings(library, { .text = words }, json));
    if (verb != "show") return fail("usage: meeting [status|start [TITLE]|stop [ID]|list|show [ID]|search QUERY] [--json]");
    return library.find(words).transform([&](const Meeting & m) { return json ? meeting_json(m, library.lines(m)) : meeting_document(m, library.lines(m), names); });
}

}  // namespace

Task<Reply> meeting_reply(Meetings & meetings, const SettingsStore & settings, std::string request) {
    std::string_view words = trim(request);
    const auto       verb  = words.substr(0, words.find(' '));
    words                  = trim(words.substr(verb.size()));
    if (verb == "start") co_return start(meetings, words);
    if (verb == "stop") co_return stop(meetings, words);

    const bool json = verb == "--json" || words == "--json" || words.ends_with(" --json");
    if (verb.empty() || verb == "--json" || verb == "status") co_return status(meetings.current(), settings->meetings_enabled, json);
    if (json) words = trim(words.substr(0, words.size() - 6));
    const auto library = meetings.library();
    const bool names   = settings->meetings_speaker_names;
    co_await background();
    auto reply = read(library, verb, words, json, names);
    co_await main_thread();
    co_return reply;
}

}  // namespace cex
