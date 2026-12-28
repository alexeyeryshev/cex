// The commands of the program `cex-tools`. The speech model does not run here.
#include "check.hpp"

#include "base/paths.hpp"
#include "net/control.hpp"
#include "store/history.hpp"
#include "tools/tools.hpp"

#include <future>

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
    CHECK_EQ(cex({ "vocab" }), "2 usage: cex vocab <export-csv|import-csv|export-hexwords|import-hexwords|add|add-cmd>\n");
    CHECK_EQ(cex({ "vocab", "export-csv" }), "0 term,sounds_like\n");
    CHECK_EQ(cex({ "vocab", "add", "Parakeet", "para keet", "parrakeet" }), "0 total=1\n");
    CHECK_EQ(cex({ "vocab", "add", "OpenCode" }), "0 total=2\n");
    CHECK_EQ(cex({ "vocab", "add", "parakeet", "pair a keet" }), "0 total=2\n");
    CHECK_EQ(cex({ "vocab", "export-csv" }), "0 term,sounds_like\nParakeet,para keet|parrakeet|pair a keet\nOpenCode,\n");
    CHECK_EQ(cex({ "vocab", "add", "  " }), "2 error: expected <term> [sounds_like...]\n");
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
TEST("modes") {
    const Home home;
    CHECK(cex({ "modes" }).starts_with("0 global\t"));
    CHECK_EQ(cex({ "modes", "list" }), cex({ "modes" }));
    CHECK_EQ(cex({ "modes", "set-style", "casual" }), "0 casual\n");
    CHECK_EQ(cex({ "modes", "cycle-style" }), "0 notes\n");
    CHECK_EQ(cex({ "modes", "cycle-style" }), "0 verbatim\n");
    CHECK(cex({ "modes", "match", "com.apple.Safari", "https://www.example.com/a?b=c" }).ends_with("\tverbatim\thost=example.com\n"));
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
    CHECK_EQ(cex({ "import-hex" }), "0 imported: 3 replacements, 1 transcripts (skipped 0 duplicates, 0 cancelled, 1 empty)\n");  // Also "opencode" and "open code".
    CHECK_EQ(cex({ "import-hex", hex }), "0 imported: 0 replacements, 0 transcripts (skipped 1 duplicates, 0 cancelled, 1 empty)\n");
    CHECK(cex({ "history", "one" }).ends_with("| one two\n"));
    CHECK_EQ(cex({ "import-hex", hex, "x" }), "2 error: unknown argument 'x' (try --help)\n");

    home.file("hex3/settings.json", "{\"vocabulary\":");
    const auto damaged = cex({ "import-hex" });
    CHECK(damaged.starts_with("1 imported: 0 replacements, 0 transcripts") && damaged.contains("\nerror: "));
}

TEST("wrong words for the speech commands") {
    const Home home;
    CHECK_EQ(cex({ "transcribe" }), "2 error: expected <file>\n");
    CHECK_EQ(cex({ "transcribe", "a", "b" }), "2 error: unknown argument 'b' (try --help)\n");
    CHECK_EQ(cex({ "transcribe", "/nowhere.wav" }), "1 error: could not decode audio file '/nowhere.wav'\n");
    CHECK_EQ(cex({ "transcribe", home.file("a.wav", "RIFF and no audio") }), std::format("1 error: could not decode audio file '{}'\n", home.dir / "a.wav"));
    CHECK_EQ(cex({ "--transcribe-wav" }), "2 error: flag --transcribe-wav requires an argument\n");
    CHECK_EQ(cex({ "--transcribe-wav", "a.wav", "--save-wav" }), "2 error: flag --save-wav requires an argument\n");
    CHECK_EQ(cex({ "--voice-pcm" }), "2 error: flag --voice-pcm requires an argument\n");
    CHECK_EQ(cex({ "--headless-daemon" }), "2 error: --headless-daemon requires --socket PATH\n");
    CHECK(cex({ "--headless-daemon", "--socket", "/nowhere/x/ctl.sock" }).starts_with("1 error: failed to open control socket /nowhere/x/ctl.sock"));
}
TEST("the daemon answers until a request stops it") {
    const Home        home;
    const std::string path = home.dir / "daemon.sock";
    auto              told = std::async(std::launch::async, [&] {
        std::string out;
        for (int i = 0; i < 500 && ask_app(path, "state", 1s).kind == Answer::no_app; ++i) ::usleep(10'000);
        for (const char * request : { "state", "mode error", "mode loud", "level 7", "level x", "set haptics 0", "history", "state", "transcribe", "transcribe /nowhere.wav", "quit" }) {
            const auto a = ask_app(path, request, 5s);
            out += (a.kind == Answer::ok ? "" : "err ") + a.text;
        }
        return out;
    });
    CHECK_EQ(cex({ "--headless-daemon", "--socket", path, "--model", home.dir / "no-model.gguf" }), "0 ");
    CHECK_EQ(told.get(), "mode=listening scope=hex-pearl level=0.42 model_loaded=false display=headless\n"
                         "ok mode=error\nerr invalid mode (expected hidden|listening|processing|error)\nok level=1\nerr invalid level (expected float 0.0..1.0)\nok haptics=0\ncount=0\n"
                         "mode=error scope=hex-pearl level=1 model_loaded=false display=headless\nerr missing WAV path\nerr could not decode audio file '/nowhere.wav'\nok quit\n");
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
