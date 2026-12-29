// The commands of `cex`. Each library that they need makes the start of the program slower.
#include "command.hpp"

#include "../base/files.hpp"
#include "../base/paths.hpp"
#include "../net/store_commands.hpp"
#include "../store/times.hpp"

#include <fcntl.h>
#include <ranges>
#include <sys/stat.h>
#include <unistd.h>

namespace cex::cli {
namespace {

using namespace std::string_view_literals;

template <class T> std::optional<T> positive(std::string_view text) {
    const auto n = parse_number<T>(trim(text));
    return n && *n > 0 ? n : std::nullopt;
}
// The name of an app, or its id. The last part of an id is also a name: "notes" is "com.apple.Notes".
bool is_app(std::string_view id, std::string_view name) { return same_app(id, name) || ends_ascii(id, std::format(".{}", trim(name))); }

// At most two minutes in the format of all recordings of Cex: 16 kHz, mono, 16 bits. The engine reads it without macOS.
// `cex-tools` looks at the other files, also at an empty one, before it loads the model.
bool short_recording(const std::string & path) {
    constexpr off_t kHeader = 44, kLongest = 120 * 32'000;
    constexpr auto  kFormat  = "WAVEfmt \x10\0\0\0\1\0\1\0\x80\x3e\0\0\0\x7d\0\0\2\0\x10\0"sv;
    const Fd        file(::open(path.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC));
    char            head[8 + kFormat.size()];
    struct stat     st{};
    return file && ::fstat(file.fd, &st) == 0 && st.st_size > kHeader && st.st_size <= kLongest && ::pread(file.fd, head, sizeof head, 0) == sizeof head &&
           std::string_view(head + 8, kFormat.size()) == kFormat;
}

}  // namespace

CommandResult history(Args & args) {
    const auto time   = [&args, now = now_ms()](std::string_view option, bool end) {
        return args.value(option, [&](auto text) { return parse_time(text, now, { .local = true, .end = end }); }, "a time such as 3d, 90m, yesterday, or 2026-12-28");
    };
    const auto since  = time("--since", false), until = time("--until", true);
    const auto app    = args.value("--app");
    const bool json   = args.flag("--json"), raw = args.flag("--raw"), oldest_first = args.flag("--oldest-first");
    const auto limit  = args.value("--limit", positive<size_t>, "positive integer").value_or(25);
    const auto remove = args.value("--delete", positive<int64_t>, "positive integer");
    const auto search = args.value("--search");
    const auto query  = search ? *search : args.word().value_or("");
    if (const auto why = args.mistake()) return wrong(*why);

    HistoryStore store(data_path("history.cexlog"), data_path("recordings"));
    const auto   h = store.open();
    if (!h) return failed(h.error());
    if (remove) {
        if (!h->get(*remove)) return failed("transcript #{} not found", *remove);
        if (const auto done = store.remove(*remove); !done) return failed(done.error());
        return tell_app(), say("deleted #{}", *remove);
    }
    std::vector<Entry> found;
    h->search(query, [&](const Entry & e) {
        if ((!since || e.created_ms >= *since) && (!until || e.created_ms < *until) && (!app || is_app(e.app, *app))) found.push_back(e);
        return oldest_first || found.size() < limit;
    });
    if (oldest_first) std::ranges::reverse(found), found.resize(std::min(found.size(), limit));
    if (json) {
        json::Writer w;
        w.open('[');
        for (const Entry & e : found) {
            w.open()("id", e.id)("created_ms", e.created_ms)("app", e.app)("text", e.text);
            if (raw) w("raw_text", e.raw.empty() ? e.text : e.raw);
            w.close();
        }
        return say("{}", w.close().text());
    }
    const auto  totals = h->totals();
    std::string lines  = std::format("Cex history: {} dictations, {} words ({})", totals.entries, totals.words, store.path());
    for (const Entry & e : found) {
        std::format_to(std::back_inserter(lines), "\n  #{} [{}] {}w {}ms->{}ms | {}", e.id, e.app, e.words, e.audio_ms, e.asr_ms, e.text);
        if (raw && !e.raw.empty() && e.raw != e.text) std::format_to(std::back_inserter(lines), "\n      raw: {}", e.raw);
    }
    return say("{}", lines);
}

CommandResult remove_dictation(Args & args) {
    std::vector<std::string_view> words{ "--delete" };
    words.append_range(args.rest());
    Args again(words);
    return history(again);
}

CommandResult setting(Args & args) {
    const auto key = args.word(), value = args.word();
    if (const auto why = args.mistake()) return wrong(*why);
    SettingsStore settings(data_path("settings.json"));
    if (value) {
        const auto now = change_setting(settings, *key, *value);
        return now ? tell_app(), say("{}={}", *key, *now) : failed(now.error());
    }
    const auto line   = [&](std::string_view name) { return std::format("{}={}", name, setting_text(*settings, name).value_or("(unset)")); };
    const auto values = key && ::isatty(STDOUT_FILENO) ? setting_values(*key) : "";  // For a person. A script reads only the value.
    if (!values.empty()) return say("{}\nvalues: {}", line(*key), values);
    return say("{}", key ? line(*key) : join(setting_keys() | std::views::transform(line), "\n"));
}

CommandResult transcribe_short(Args & args) {
    std::vector         words = Args(args).rest();
    const SettingsStore settings(data_path("settings.json"));
    const bool          json  = args.flag("--json");
    const LoadOptions   model = load_options(args, *settings);
    const std::string   path(args.word().value_or(""));
    if (args.mistake() || !short_recording(path)) {
        words.insert(words.begin(), "transcribe");
        return become("cex-tools", words);
    }
    const auto engine = EngineLibrary::load();
    if (!engine) return failed(engine.error());
    // Reads the file while the model loads.
    const auto t = (*engine)->transcribe_file(model, path, speech_options(model, *settings));
    return t ? print_transcript(*t, *settings, json) : failed(t.error());
}

CommandResult control(Args & args) {
    const auto        socket  = args.value("--socket");
    const auto        seconds = args.value("--timeout", parse_number<uint16_t>, "a number of seconds");
    const std::string path    = socket ? std::string(*socket) : data_path("ctl.sock");
    std::vector<std::string> words;
    for (const auto word : args.rest()) words.emplace_back(word);
    if (const auto why = args.mistake()) return wrong(*why);
    if (words.empty()) return wrong("expected <command>, for example: cex ctl state");
    // The app has another working folder.
    if (words.size() == 2 && (words[0] == "reload-shaders" || words[0] == "screenshot" || words[0] == "transcribe")) words[1] = full_path(words[1]);

    const Answer           answer = ask_app(path, join(words, " "), std::chrono::seconds(seconds.value_or(10)));
    const std::string_view text   = trim(answer.text);
    switch (answer.kind) {
        case Answer::no_app:    return failed("Cex is not running ({})", path);
        case Answer::no_answer: return failed("Cex did not answer ({})", path);
        case Answer::error:     return failed("{}", text);
        case Answer::ok:        break;
    }
    auto r = say("{}", text);
    r.code = words[0] == "shader-status" && text.contains("status=error");
    return r;
}

}  // namespace cex::cli
