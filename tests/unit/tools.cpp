// The commands of the program `cex-tools`. The speech model does not run here.
#include "check.hpp"

#include "audio/file.hpp"
#include "base/paths.hpp"
#include "net/control.hpp"
#include "store/history.hpp"
#include "tools/tools.hpp"

#include <future>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>

namespace cex::cli {
namespace {

// A new data folder, and no data of Hex.
struct Home {
    const TempFolder dir;
    Home() {
        ::setenv("CEX_HOME", dir.path.c_str(), 1);
        ::setenv("HEX_APPLICATION_SUPPORT_DIR", (dir / "hex3").c_str(), 1);
        ::setenv("BLOOD_HEX_HOME", (dir / "hex4").c_str(), 1);
    }
    std::string file(std::string_view name, std::string_view text) const {
        CHECK(write_file(dir / name, text));
        return dir / name;
    }
};
// "CODE OUTPUT" or "CODE ERROR".
std::string cex(std::vector<std::string_view> words) {
    const auto r = run_tool(words);
    return std::format("{} {}{}", r.code, r.out, r.err);
}

}  // namespace

TEST("the help shows each command") {
    const std::string help = cex({});
    CHECK(help.starts_with(std::format("0 Cex {} — native voice dictation in C++\n\nUsage:\n", kVersion)));
    for (const char * line : { "\n  cex transcribe FILE", "\n  cex history [QUERY]", "\n  cex ctl [--socket PATH]", "\n  cex app [--open-settings]", "Hex 4 also work: --history --setting --import-hex" }) CHECK(help.contains(line));
    for (const std::string_view line : split(help, '\n')) CHECK(count_chars(line) <= 170);
    CHECK_EQ(cex({ "--help" }), help);
    for (const auto command : { "history", "meetings", "mcp", "scripts" }) CHECK_EQ(cex({ command, "--help" }), help);
    CHECK_EQ(cex({ "vocab", "-h" }), help);
    CHECK_EQ(cex({ "--version" }), std::format("0 cex {}\n", kVersion));
    CHECK_EQ(cex({ "nonsense" }), "2 error: unknown argument 'nonsense' (try --help)\n");
    CHECK_EQ(cex({ "--nonsense", "vocab" }), "2 error: unknown argument '--nonsense' (try --help)\n");
    CHECK_EQ(cex({ "--db", "/nowhere", "nonsense" }), "2 error: unknown argument 'nonsense' (try --help)\n");
}
TEST("the options of the app also work without the word app") {
    const Home home;  // There is no app next to this program.
    const auto no_app = std::format("1 error: cannot start {}/cex-app: No such file or directory\n", executable_dir());
    CHECK_EQ(cex({ "app", "--hidden" }), no_app);
    CHECK_EQ(cex({ "-v", "--open-settings" }), no_app);
    CHECK_EQ(cex({ "--scope", "silk-braid", "--hotkey", "fn" }), no_app);
    CHECK_EQ(cex({ "setting", "scope" }), "0 scope=silk-braid\n");
    CHECK_EQ(cex({ "setting", "hotkey" }), "0 hotkey=fn\n");
    CHECK(cex({ "app", "--scope", "round" }).starts_with("2 error: "));
    CHECK_EQ(cex({ "app", "--scope" }), "2 error: flag --scope requires an argument\n");
    CHECK_EQ(cex({ "--headless-render", "a.png", "--scope", "ghost-matrix" }), no_app);
    CHECK_EQ(cex({ "setting", "scope" }), "0 scope=silk-braid\n");  // A picture does not change the settings.
}

TEST("vocab") {
    const Home home;
    CHECK_EQ(cex({ "vocab" }), "2 usage: cex vocab <list|add|remove|add-cmd|export-csv|import-csv|export-hexwords|import-hexwords>\n");
    CHECK_EQ(cex({ "vocab", "export-csv" }), "0 term,sounds_like\n");
    CHECK_EQ(cex({ "vocab", "add", "Parakeet", "para keet", "parrakeet" }), "0 total=1\n");
    CHECK_EQ(cex({ "vocab", "add", "OpenCode" }), "0 total=2\n");
    CHECK_EQ(cex({ "vocab", "add", "parakeet", "pair a keet" }), "0 total=2\n");
    CHECK_EQ(cex({ "vocab", "export-csv" }), "0 term,sounds_like\nParakeet,para keet|parrakeet|pair a keet\nOpenCode,\n");
    CHECK_EQ(cex({ "vocab", "add", "  " }), "2 error: expected <term> [sounds_like...]\n");
    {  // A term takes the rules that do the same.
        SettingsStore settings(data_path("settings.json"));
        CHECK(settings.update([](Settings & s) { s.replacements = { { "web kit", "WebKit" }, { "webkit", "wk" } }; }).has_value());
        CHECK_EQ(cex({ "vocab", "add", "WebKit", "web kit" }), "0 total=3\n");
        settings.reload();
        CHECK(settings->replacements == std::vector<Replacement>{ { "webkit", "wk" } });
        CHECK(settings.update([](Settings & s) { s.vocabulary.pop_back(); }).has_value());
    }
    CHECK_EQ(cex({ "vocab", "add" }), "2 error: expected <term> [sounds_like...]\n");

    CHECK_EQ(cex({ "vocab", "import-csv", home.file("a.csv", "term,sounds_like\nAlpha,al fa|alfa\nOpenCode,open code\n") }), "0 imported=2 total=3\n");
    const std::string words = cex({ "vocab", "export-hexwords" });
    CHECK(words.starts_with("0 ") && words.contains("Alpha"));
    {
        const Home other;
        CHECK_EQ(cex({ "vocab", "import-hexwords", other.file("a.hexwords", words.substr(2)) }), "0 imported=3 total=3\n");
        CHECK_EQ(cex({ "vocab", "export-hexwords" }), words);
        CHECK(cex({ "vocab", "import-hexwords", other.file("bad.hexwords", "{\"words\":") }).starts_with("1 error: "));
        CHECK(cex({ "vocab", "import-csv", "/nowhere.csv" }).starts_with("1 error: cannot open /nowhere.csv"));
        CHECK_EQ(cex({ "vocab", "import-csv" }), "2 error: expected <file>\n");
    }
    ::setenv("CEX_HOME", home.dir.path.c_str(), 1);
    CHECK_EQ(cex({ "vocab", "add-cmd", "sig", "my signature", "Best,\nAlex" }), "0 commands=1\n");
    CHECK_EQ(cex({ "vocab", "add-cmd", "sig", "my signature" }), "2 error: expected <id> <trigger> <replacement>\n");
}
TEST("the list of the vocabulary") {
    const Home home;
    const std::pair<std::vector<std::string_view>, const char *> cases[] = {
        { { "list" }, "0 The vocabulary is empty.\n" },
        { { "list", "--json" }, "0 []\n" },
        { { "add", "Zoë", "zoey, the cat", "zo|e" }, "0 total=1\n" },  // Each word of the command is one sound.
        { { "add", "OpenCode" }, "0 total=2\n" },
        { { "list" }, "0 Zoë\tzoey, the cat, zo|e\nOpenCode\n" },
        { { "list", "--json" }, R"(0 [{"term":"Zoë","sounds_like":["zoey, the cat","zo|e"]},{"term":"OpenCode","sounds_like":[]}])" "\n" },
        { { "remove" }, "2 error: expected <term>\n" },
        { { "remove", "Open", "Code" }, "2 error: expected <term>\n" },
        { { "remove", "Open" }, "1 error: the vocabulary has no term 'Open'\n" },
        { { "remove", " ZOË " }, "0 total=1\n" },
        { { "list" }, "0 OpenCode\n" },
        { { "remove", "opencode" }, "0 total=0\n" },
    };
    for (auto [words, want] : cases) words.insert(words.begin(), "vocab"), CHECK_EQ(cex(words), want);
    CHECK_EQ(cex({ "vocabulary", "list" }), "0 The vocabulary is empty.\n");
    const auto latin = home.file("latin.csv", "term,sounds_like\nCaf\xe9,cafe\n");
    CHECK_EQ(cex({ "vocab", "import-csv", latin }), std::format("1 error: {} is not a text in UTF-8\n", latin));
    CHECK_EQ(cex({ "vocab", "list" }), "0 The vocabulary is empty.\n");
}
TEST("modes") {
    const Home home;
    CHECK(cex({ "modes" }).starts_with("0 global\t"));
    CHECK_EQ(cex({ "modes", "list" }), cex({ "modes" }));
    CHECK_EQ(cex({ "modes", "set-style", " Casual" }), "0 casual\n");
    CHECK_EQ(cex({ "modes", "cycle-style" }), "0 notes\n");
    CHECK_EQ(cex({ "modes", "cycle-style" }), "0 verbatim\n");
    CHECK(cex({ "modes", "match", "com.apple.Safari", "https://www.example.com/a?b=c" }).ends_with("\tverbatim\thost=example.com\n"));
    {
        SettingsStore settings(data_path("settings.json"));
        CHECK(settings.update([](Settings & s) { s.dictation_modes.push_back({ .id = "post", .name = "Post", .apps = { "Mail" }, .style = Style::casual }); }).has_value());
        CHECK_EQ(cex({ "modes", "match", "com.apple.mail" }), "0 post\tcasual\thost=\n");  // A part of the id is enough.
        CHECK_EQ(cex({ "modes", "match", "com.apple.Notes" }), "0 global\tverbatim\thost=\n");
        CHECK(settings.update([](Settings & s) { s.dictation_modes.pop_back(); }).has_value());
    }
    CHECK_EQ(cex({ "modes", "preview", "casual", "Hello there. This is it." }).substr(0, 2), "0 ");
    CHECK_EQ(cex({ "modes", "preview", "loud", "x" }), "2 error: invalid style (verbatim|polished|casual|notes)\n");
    CHECK_EQ(cex({ "modes", "preview", "casual" }), "2 error: expected <style> <text>\n");
    CHECK_EQ(cex({ "modes", "set-style", "loud" }), "2 error: invalid style (verbatim|polished|casual|notes)\n");
    CHECK_EQ(cex({ "modes", "x" }), "2 usage: cex modes <list|match|set-style|cycle-style|preview>\n");
}
TEST("the JSON of the API without a server") {
    const Home   home;
    HistoryStore history(data_path("history.cexlog"), data_path("recordings"));
    CHECK(history.add({ .created_ms = 5, .text = "a small test", .app = "Mail" }) && history.add({ .created_ms = 6, .text = "another one", .app = "Mail" }));
    CHECK(cex({ "api" }).starts_with("0 {\"version\":6,"));
    CHECK_EQ(cex({ "api", "capabilities" }), cex({ "api" }));
    CHECK(cex({ "api", "history-json", "--q", "small" }).starts_with(R"(0 {"version":1,"total":2,"total_words":5,"entries":[{"id":1,"created_ms":5,)"));
    CHECK(cex({ "api", "history-json", "--limit", "1" }).contains("another one") && !cex({ "api", "history-json", "--limit", "1" }).contains("small"));
    CHECK_EQ(cex({ "api", "history-json", "--limit", "0" }), cex({ "api", "history-json" }));
    CHECK_EQ(cex({ "api", "history-json", "--limit", "+1" }), cex({ "api", "history-json", "--limit", "1" }));
    CHECK_EQ(cex({ "api", "history-json", "--limit", " 1 " }), "2 error: invalid --limit ' 1 ' (expected a number)\n");
    CHECK_EQ(cex({ "api", "meetings-json", "--dir", home.dir.path }), "0 {\"version\":1,\"meetings\":[]}\n");
    CHECK_EQ(cex({ "api", "update-check", "--current", "1.2.3" }), "0 {\"ok\":true,\"status\":\"offline\",\"current_version\":\"1.2.3\"}\n");
    CHECK(cex({ "api", "update-check", "--manifest", home.file("bad.json", "{") }).starts_with("1 {\"ok\":false,\"error\":"));
    CHECK_EQ(cex({ "api", "x" }), "2 usage: cex api <capabilities|history-json|meetings-json|update-check>\n");
    CHECK_EQ(cex({ "api", "--limit", "x" }), "2 error: invalid --limit 'x' (expected a number)\n");
}

TEST("import-hex") {
    const Home        home;
    const std::string hex = home.dir / "hex3";
    CHECK_EQ(cex({ "import-hex" }), std::format("1 error: neither settings.json nor history.json found in {}\n", hex));
    CHECK(make_folders(hex));
    home.file("hex3/settings.json", R"({"vocabulary":["OpenCode"],"dictation_processing":{"default_mode":{"replacements":[{"matched_phrase":"hex three","output":"Hex 3"}]}}})");
    home.file("hex3/history.json", R"({"entries":[{"id":1,"timestamp_ms":1700000000000,"final_text":"one two","raw_text":"one two","application":"Mail"},
                                                   {"id":2,"timestamp_ms":1700000001000,"final_text":"","raw_text":"","application":"Mail"}],"next_id":3})");
    CHECK_EQ(cex({ "import-hex", "--dry-run" }), cex({ "--import-hex", hex, "--dry-run" }));
    CHECK_EQ(cex({ "history" }).substr(0, 32), "0 Cex history: 0 dictations, 0 w");  // A dry run changes nothing.
    CHECK_EQ(cex({ "import-hex" }), "0 imported: 1 replacements, 1 vocabulary term, 1 transcripts (skipped 0 duplicates, 0 cancelled, 1 empty)\n");
    CHECK_EQ(cex({ "import-hex", hex }), "0 imported: 0 replacements, 0 transcripts (skipped 1 duplicates, 0 cancelled, 1 empty)\n");
    CHECK(cex({ "history", "one" }).ends_with("| one two\n"));
    CHECK_EQ(cex({ "import-hex", hex, "x" }), "2 error: unknown argument 'x' (try --help)\n");

    home.file("hex3/settings.json", "{\"vocabulary\":");
    const auto damaged = cex({ "import-hex" });
    CHECK(damaged.starts_with("1 imported: 0 replacements, 0 transcripts") && damaged.contains("\nerror: "));
    home.file("hex3/settings.json", R"({"dictation_processing":{"modes":[{"name":""}]}})");
    home.file("hex3/history.json", R"({"entries":5})");
    CHECK_EQ(cex({ "import-hex" }), "1 skipped (unsupported): unnamed mode\nerror: invalid Hex history.json: missing entries array\n");
}

TEST("wrong words for the speech commands") {
    const Home home;
    CHECK_EQ(cex({ "transcribe" }), "2 error: expected <file>\n");
    CHECK_EQ(cex({ "transcribe", "a", "b" }), "2 error: unknown argument 'b' (try --help)\n");
    CHECK_EQ(cex({ "transcribe", "/nowhere.wav" }), "1 error: could not decode audio file '/nowhere.wav'\n");
    CHECK_EQ(cex({ "transcribe", home.file("a.wav", "RIFF and no audio") }), std::format("1 error: could not decode audio file '{}'\n", home.dir / "a.wav"));
    // The error of an empty file comes before the load of the model, which is not here.
    const std::string empty = home.dir / "empty.wav", no_audio = "1 error: transcribe failed: the file contains no audio\n";
    CHECK(write_wav(empty, {}) && cex({ "transcribe", empty }) == no_audio && cex({ "--transcribe-wav", empty }) == no_audio && cex({ "--transcribe-wav", empty, "--stream" }) == no_audio);
    CHECK_EQ(cex({ "--transcribe-wav" }), "2 error: flag --transcribe-wav requires an argument\n");
    CHECK_EQ(cex({ "--transcribe-wav", "a.wav", "--save-wav" }), "2 error: flag --save-wav requires an argument\n");
    for (const char * command : { "transcribe", "--transcribe-wav" }) {
        CHECK(cex({ command, empty, "--lang", "DE" }) == no_audio && cex({ command, empty, "--lang" }) == "2 error: flag --lang requires an argument\n");
        CHECK_EQ(cex({ command, empty, "--lang", "--cpu" }), "2 error: invalid --lang '--cpu' (expected auto or ISO language code)\n");
    }
    CHECK_EQ(cex({ "--voice-pcm" }), "2 error: flag --voice-pcm requires an argument\n");
    CHECK_EQ(cex({ "--headless-daemon" }), "2 error: --headless-daemon requires --socket PATH\n");
    CHECK(cex({ "--headless-daemon", "--socket", "/nowhere/x/ctl.sock" }).starts_with("1 error: failed to open control socket /nowhere/x/ctl.sock"));
}
TEST("the daemon answers until a request stops it") {
    const Home        home;
    const std::string path = home.dir / "daemon.sock", empty = "transcribe " + home.dir / "empty.wav";
    CHECK(write_wav(home.dir / "empty.wav", {}));
    auto              told = std::async(std::launch::async, [&] {
        std::string out;
        for (int i = 0; i < 500 && ask_app(path, "state", 1s).kind == Answer::no_app; ++i) ::usleep(10'000);
        for (const char * request : { "state", "mode error", "mode loud", "level 7", "level x", "set haptics 0", "history", "inspect", "transcribe", "transcribe /nowhere.wav", empty.c_str(), "mode idle", "mode recording", "mode finalizing",
                                      "level 1e0", "models", "meeting", "meeting status --json", "meeting start", "meeting stop 7", "meeting list", "meeting list --json", "meeting search", "snippets", "quit" }) {
            const auto a = ask_app(path, request, 5s);
            out += (a.kind == Answer::ok ? "" : "err ") + a.text;
        }
        return out;
    });
    CHECK_EQ(cex({ "--headless-daemon", "--socket", path, "--model", home.dir / "no-model.gguf" }), "0 ");
    CHECK_EQ(told.get(), "mode=listening scope=hex-pearl level=0.42 model_loaded=false display=headless\n"
                         "ok mode=error\nerr invalid mode (expected hidden|listening|processing|error)\nok level=1\nerr invalid level (expected float 0.0..1.0)\nok haptics=0\ncount=0\n"
                         "mode=error scope=hex-pearl level=1 model_loaded=false display=headless\nerr missing WAV path\nerr could not decode audio file '/nowhere.wav'\nerr the file contains no audio\n"
                         "ok mode=hidden\nok mode=listening\nok mode=processing\nerr invalid level (expected float 0.0..1.0)\nnone\nstate=idle id=none enabled=false\n{\"state\":\"idle\"}\n"
                         "err live mode only\nerr live mode only\nNo recorded meetings.\n[]\nerr missing search query\n"
                         "err usage: snippets <trigger=>text;trigger=>text> (\"get snippets\" shows them)\nok quit\n");
}

// An app that answers one request, and then ends after a moment. It is another process, because `cex quit` waits for its end.
class FakeApp : NoCopy {
  public:
    FakeApp(std::string_view reply, std::string * request = nullptr) : request_(request) {
        sockaddr_un a{ .sun_len = sizeof a, .sun_family = AF_UNIX, .sun_path = {} };
        data_path("ctl.sock").copy(a.sun_path, sizeof a.sun_path - 1);
        int ready[2], heard[2];
        CHECK(::pipe(ready) == 0 && ::pipe(heard) == 0);
        const std::string answer(reply);
        if (pid_ = ::fork(); pid_ == 0) {  // Only system calls in the child.
            char      part[256];
            const int s = ::socket(AF_UNIX, SOCK_STREAM, 0);
            ::unlink(a.sun_path);
            if (::bind(s, reinterpret_cast<const sockaddr *>(&a), sizeof a) != 0 || ::listen(s, 1) != 0 || ::write(ready[1], "x", 1) != 1) ::_exit(1);
            const int     client = ::accept(s, nullptr, nullptr);
            const ssize_t n      = ::read(client, part, sizeof part);
            if (n <= 0 || ::write(heard[1], part, static_cast<size_t>(n)) != n || ::write(client, answer.data(), answer.size()) < 0) ::_exit(1);
            ::close(client), ::close(s), ::unlink(a.sun_path);
            ::usleep(200'000);
            ::_exit(0);
        }
        ::close(ready[1]), ::close(heard[1]);
        char go = 0;
        CHECK(::read(ready[0], &go, 1) == 1);
        ::close(ready[0]);
        heard_ = heard[0];
    }
    ~FakeApp() {
        char       part[256];
        const auto n = ::read(heard_, part, sizeof part);
        if (request_ && n > 0) *request_ = trim(std::string_view(part, static_cast<size_t>(n)));
        ::close(heard_);
        ::waitpid(pid_, nullptr, 0);
    }
    [[nodiscard]] int  pid() const { return pid_; }
    [[nodiscard]] bool runs() const { return ::kill(pid_, 0) == 0 && ::waitpid(pid_, nullptr, WNOHANG) == 0; }

  private:
    pid_t         pid_   = 0;
    int           heard_ = -1;
    std::string * request_;
};
TEST("the commands for the running app") {
    const Home home;
    // The words, the answer of the app, the request, and the result. Without an answer there is no app.
    struct Case {
        std::vector<std::string_view> words;
        const char *                  answer;
        const char *                  request;
        std::string                   want;
    };
    const std::string no_app = "3 error: Cex is not running\n", no_bundle = std::format("1 error: {} is not in an app\n", executable_dir());
    const Case        cases[] = {
        { { "status" }, nullptr, "", "3 Cex is not running\n" },
        { { "status", "--json" }, nullptr, "", "3 {\"running\":false}\n" },
        { { "status", "now" }, nullptr, "", "2 error: unknown argument 'now' (try --help)\n" },
        { { "quit" }, nullptr, "", no_app },
        { { "paste-last" }, nullptr, "", no_app },
        { { "launch-at-login" }, nullptr, "", no_app },
        { { "meetings", "copy-last" }, nullptr, "", no_app },
        { { "launch-at-login", "yes" }, nullptr, "", "2 error: expected on or off\n" },
        { { "start" }, nullptr, "", no_bundle },    // This program is not in an app, so nothing starts.
        { { "restart" }, nullptr, "", no_bundle },
        { { "status", "--json" }, "ok\n{\"running\":true}\n", "framed status", "0 {\"running\":true}\n" },
        { { "status" }, "err\nerr unknown command\n", "framed status", "1 error: unknown command\n" },
        { { "paste-last" }, "ok\nok pasting\n", "framed paste-last", "0 ok pasting\n" },
        { { "paste-last" }, "err\nerr there is nothing to paste\n", "framed paste-last", "1 error: there is nothing to paste\n" },
        { { "launch-at-login" }, "ok\nlaunch-at-login=off\n", "framed launch-at-login", "0 launch-at-login=off\n" },
        { { "launch-at-login", "on" }, "ok\nlaunch-at-login=on\n", "framed launch-at-login on", "0 launch-at-login=on\n" },
        { { "meetings", "copy-last" }, "ok\nok copied\n", "framed meeting copy-last", "0 ok copied\n" },
        { { "quit" }, "err\nerr busy: a dictation is active\n", "framed quit if-idle", "1 error: busy: a dictation is active\n" },
        { { "restart" }, "err\nerr busy: a dictation is active\n", "framed quit if-idle", "1 error: busy: a dictation is active\n" },
        { { "restart", "--force" }, "ok\nok quit\n", "framed quit", no_bundle },
    };
    for (const auto & c : cases) {
        std::string request;
        if (c.answer) CHECK_EQ((FakeApp(c.answer, &request), cex(c.words)), c.want);
        else CHECK_EQ(cex(c.words), c.want);
        CHECK_EQ(request, c.request);
    }
    {
        const FakeApp app("ok\nok quit\n");
        const auto    start = Clock::now();
        CHECK(app.runs() && cex({ "quit" }) == "0 Cex quit\n" && Clock::now() - start > 150ms && run_until([&] { return !app.runs(); }));  // It waits for the end of the process.
    }
    const FakeApp app("ok\nmode=hidden\n");
    CHECK_EQ(cex({ "start" }), std::format("0 Cex runs already (process {})\n", app.pid()));
}
TEST("the texts of the commands for the running app") {
    const auto status = json::parse(R"({"running":true,"app_version":"4.0.0","pid":77,"memory_footprint_bytes":52428800,"dictation":"idle","meeting":{"state":"recording","id":"m1","title":"Sync","elapsed_seconds":65},
                                        "model":{"name":"parakeet.gguf","state":"ready"},"permissions":{"microphone":"granted","screen_recording":"unknown"},"shortcuts":"running","window_open":false})");
    CHECK_EQ(status_text(*status), "Cex 4.0.0 runs (process 77, 50.0 MB)\ndictation     idle\nmeeting       recording \"Sync\", 1:05\nmodel         parakeet.gguf (ready)\nshortcuts     running\n"
                                   "permissions   microphone granted\n              screen recording unknown");
    CHECK(status_text(*json::parse(R"({"meeting":{"state":"idle"},"model":{"name":"","state":"unavailable"}})")).contains("\nmeeting       idle\nmodel         none\n"));
    CHECK(status_text(*json::parse("{}")).contains("\nmodel         none\n"));  // An app with another version.

    CHECK_EQ(join(open_words("/Applications/Cex.app/Contents/MacOS", ""), " "), "/usr/bin/open -g /Applications/Cex.app");
    CHECK_EQ(join(open_words("/A B/Cex.app/Contents/MacOS", "/data x"), "|"), "/usr/bin/open|-g|--env|CEX_HOME=/data x|/A B/Cex.app");
    CHECK(open_words("/opt/homebrew/bin", "").empty() && open_words("", "").empty());

    CHECK_EQ(join(log_words(false, "2d"), "|"), "show|--style|compact|--predicate|subsystem == \"local.cex\"|--last|2d");
    CHECK_EQ(join(log_words(true, "1h"), "|"), "stream|--style|compact|--predicate|subsystem == \"local.cex\"");
    for (const std::string_view bad : { "", "1", "h", "0h", "-1h", "1y", "1 h" }) CHECK_EQ(cex({ "logs", "--last", bad }), std::format("2 error: invalid --last '{}' (expected a time such as 30m, 1h, or 2d)\n", bad));
}

TEST("the commands of the other modules") {
    const Home home;
    CHECK_EQ(cex({ "meetings", "list" }), "0 No recorded meetings.\n");
    CHECK_EQ(cex({ "annotate", "list" }), "0 ");
    CHECK(cex({ "router", "config" }).starts_with("0 {\"send_captures\":true,"));
    CHECK(cex({ "scripts", "status", "--dir", home.dir / "scripts" }).starts_with("0 state: notConfigured\n"));
    // Hex 4 has these names.
    CHECK_EQ(cex({ "--meetings", "list" }), cex({ "meetings", "list" }));
    CHECK_EQ(cex({ "--router", "config" }), cex({ "router", "config" }));
    CHECK_EQ(cex({ "--annotate", "list" }), cex({ "annotate", "list" }));
    CHECK_EQ(cex({ "--commands", "status", "--dir", home.dir / "scripts" }), cex({ "scripts", "status", "--dir", home.dir / "scripts" }));
}

}  // namespace cex::cli
