// The commands of the program `cex`. tests/unit/tools.cpp has the others.
#include "check.hpp"

#include "base/paths.hpp"
#include "cli/command.hpp"
#include "net/store_commands.hpp"
#include "store/history.hpp"

#include <future>

namespace cex::cli {
namespace {

using Words = std::vector<std::string_view>;

struct Home {
    const TempFolder dir;
    Home() { ::setenv("CEX_HOME", dir.path.c_str(), 1); }
};

// "CODE OUTPUT" or "CODE ERROR".
std::string text(const CommandResult & r) { return std::format("{} {}{}", r.code, r.out, r.err); }
std::string text(CommandResult (*command)(Args &), Words words) {
    Args args(words);
    return text(command(args));
}

}  // namespace

TEST("options can have any order") {
    const Words words{ "find", "--limit", "5", "--json", "--limit", "7", "more" };
    Args        args(words);
    CHECK(args.flag("--json") && !args.flag("--json") && args.given("--json") && !args.given("--cpu"));
    CHECK(args.value("--limit", parse_number<int>, "a number") == 7 && !args.value("--limit"));
    CHECK(args.word() == "find" && args.word() == "more" && !args.word() && !args.mistake());
}
TEST("the first mistake of the user") {
    const auto mistake = [](Words words) {
        Args args(words);
        args.flag("--json");
        args.value("--limit", parse_number<int>, "a number");
        args.value("--name");
        args.word();
        return args.mistake().value_or("none");
    };
    CHECK_EQ(mistake({}), "none");
    CHECK_EQ(mistake({ "a", "--json", "--name", "--x" }), "none");
    CHECK_EQ(mistake({ "a", "b" }), "unknown argument 'b' (try --help)");
    CHECK_EQ(mistake({ "--jsn", "a" }), "unknown argument '--jsn' (try --help)");
    CHECK_EQ(mistake({ "a", "--name" }), "flag --name requires an argument");
    CHECK_EQ(mistake({ "--limit", "x", "--name" }), "invalid --limit 'x' (expected a number)");
    CHECK_EQ(mistake({ "--limit", "4", "--limit" }), "flag --limit requires an argument");
}

TEST("finds the command") {
    constexpr Command kCommands[] = {
        { "echo|--echo", {}, {}, [](Args & a) { return say("{}", join(a.rest(), " ")); } },
        { "guide", {}, {}, [](Args & a) { return say("guide {}", join(a.rest(), " ")); }, true },
    };
    const auto out = [&](Words words) { return text(run(kCommands, words, [](Args & args) { return wrong(args.mistake().value_or("no words")); })); };
    CHECK_EQ(out({ "echo", "a", "echo" }), "0 a echo\n");
    CHECK_EQ(out({ "--x", "--echo", "b" }), "0 --x b\n");
    CHECK_EQ(out({ "guide", "--echo", "--help" }), "0 guide --echo --help\n");
    for (const Words & words : { Words{ "--version" }, { "-V" }, { "--version", "--help" } }) CHECK_EQ(out(words), std::format("0 cex {}\n", kVersion));

    const auto unknown = [](std::string_view word) { return std::format("2 error: unknown argument '{}' (try --help)\n", word); };
    CHECK_EQ(out({}), "2 error: no words\n");
    CHECK_EQ(out({ "a", "--echo", "b" }), unknown("a"));
    CHECK_EQ(out({ "--x", "echo" }), unknown("--x"));
    CHECK_EQ(out({ "echo", "--help" }), unknown("--help"));
    for (const auto word : { "--help", "-h", "--cho", "" }) CHECK_EQ(out({ word }), unknown(word));

    // The options of all commands can have each place.
    const Home home;
    CHECK_EQ(out({ "--db", home.dir.path, "-v", "echo", "a" }), "0 a\n");
    CHECK_EQ(out({ "--verbose", "echo", "a", "--db", home.dir.path }), "0 a\n");
    CHECK_EQ(out({ "--db", home.dir.path, "a" }), unknown("a"));
    CHECK_EQ(out({ "echo", "--db" }), "2 error: flag --db requires an argument\n");
    CHECK_EQ(environment("CEX_VERBOSE"), "1");
    ::unsetenv("CEX_VERBOSE");
}
TEST("--db selects the data folder") {
    const Home        home;
    const std::string dir = home.dir.path;
    const auto        folder = [](std::string_view db) {
        constexpr Command kCommands[] = { { "folder", {}, {}, [](Args &) { return say("{}", data_path()); } } };
        const Words       words{ "folder", "--db", db };
        return std::string(trim(run(kCommands, words, {}).out));
    };
    const auto same = [](std::string a, const std::string & b) { return a.ends_with('/') ? a == b + "/" : a == b; };
    CHECK(same(folder(dir), dir));
    CHECK(same(folder(dir + "/history.sqlite"), dir));
    CHECK(same(folder(dir + "/new"), dir + "/new"));  // Nothing is there yet.
}
TEST("the version is the version of the app") {
    const auto plist = read_file(resource_path("Info.plist"), 1 << 20);
    CHECK(plist && plist->contains(std::format("<key>CFBundleShortVersionString</key><string>{}</string>", kVersion)));
}

TEST("history") {
    const Home   home;
    HistoryStore store(data_path("history.cexlog"), data_path("recordings"));
    CHECK_EQ(text(history, {}), std::format("0 Cex history: 0 dictations, 0 words ({})\n", store.path()));
    CHECK(store.add({ .created_ms = 5, .audio_ms = 1200, .asr_ms = 14, .text = "The café is open", .app = "Slack" }));
    CHECK(store.add({ .created_ms = 6, .audio_ms = 900, .asr_ms = 12, .text = "say \"yes\"", .app = "Mail" }));
    CHECK(store.add({ .created_ms = 7, .audio_ms = 100, .asr_ms = 9, .text = "Cafeteria", .app = "Mail" }));

    const std::string total = std::format("0 Cex history: 3 dictations, 7 words ({})\n", store.path());
    CHECK_EQ(text(history, { "cafe" }), total + "  #3 [Mail] 1w 100ms->9ms | Cafeteria\n  #1 [Slack] 4w 1200ms->14ms | The café is open\n");
    CHECK_EQ(text(history, { "--search", "cafe", "--limit", "1" }), total + "  #3 [Mail] 1w 100ms->9ms | Cafeteria\n");
    CHECK_EQ(text(history, { "nothing" }), total);
    CHECK_EQ(text(history, { "yes", "--json" }), "0 [{\"id\":2,\"created_ms\":6,\"app\":\"Mail\",\"text\":\"say \\\"yes\\\"\"}]\n");
    CHECK_EQ(text(history, { "nothing", "--json" }), "0 []\n");

    CHECK_EQ(text(history, { "--delete", "+1" }), "2 error: invalid --delete '+1' (expected positive integer)\n");
    CHECK_EQ(text(history, { "--limit", "0" }), "2 error: invalid --limit '0' (expected positive integer)\n");
    CHECK_EQ(text(history, { "two", "words" }), "2 error: unknown argument 'words' (try --help)\n");
    CHECK_EQ(text(history, { "--delete", "-1" }), "2 error: invalid --delete '-1' (expected positive integer)\n");
    CHECK_EQ(text(history, { "--delete", "9" }), "1 error: transcript #9 not found\n");
    CHECK_EQ(text(history, { "--delete", " 1 " }), "0 deleted #1\n");
    CHECK_EQ(text(remove_dictation, { "3" }), "0 deleted #3\n");
    CHECK_EQ(text(remove_dictation, {}), "2 error: flag --delete requires an argument\n");
    CHECK_EQ(store.open()->totals().entries, 1u);

    CHECK(write_file(store.path(), "This is not a history."));
    CHECK(text(history, {}).starts_with("1 error: "));
}
TEST("filters of the history") {
    constexpr int64_t kMinute = 60'000, kHour = 60 * kMinute, kDay = 24 * kHour;
    const Home        home;
    const int64_t     now = now_ms();
    HistoryStore      store(data_path("history.cexlog"), data_path("recordings"));
    CHECK(store.add({ .created_ms = now - 10 * kDay, .text = "one alpha", .app = "com.apple.Notes", .raw = "um one alpha" }));
    CHECK(store.add({ .created_ms = now - 2 * kDay, .text = "two alpha", .app = "com.apple.mail" }));
    CHECK(store.add({ .created_ms = now - 3 * kHour, .text = "three beta", .app = "com.tinyspeck.slackmacgap", .raw = "three beta" }));
    CHECK(store.add({ .created_ms = now - 5 * kMinute, .text = "four gamma", .app = "Notes" }));
    const auto ids = [](Words words) {
        words.push_back("--json");
        const auto  r    = text(history, words);
        const auto  list = json::parse(std::string_view(r).substr(2));
        std::string out;
        if (CHECK(r.starts_with("0 ") && list && list->array()))
            for (const auto & e : *list->array()) std::format_to(std::back_inserter(out), "{} ", e.num("id"));
        return out;
    };
    const std::string later = std::to_string(now - kHour);
    const std::pair<Words, const char *> cases[] = {
        { {}, "4 3 2 1 " },
        { { "--since", "3d" }, "4 3 2 " },
        { { "--until", "3d" }, "1 " },
        { { "--since", " 72 h ", "--until", later }, "3 2 " },
        { { "--since", "1h", "--until", "2h" }, "" },
        { { "--app", "notes" }, "4 1 " },
        { { "--app", "com.apple.MAIL" }, "2 " },
        { { "--app", "apple" }, "" },  // Not a part in the middle.
        { { "alpha", "--oldest-first" }, "1 2 " },
        { { "--oldest-first", "--limit", "2" }, "1 2 " },
        { { "--limit", " 2 " }, "4 3 " },
        { { "--app", "notes", "--limit", "1", "--since", "30d" }, "4 " },
    };
    for (const auto & [words, want] : cases) CHECK_EQ(ids(words), want);
    CHECK_EQ(text(history, { "--since", "soon" }), "2 error: invalid --since 'soon' (expected a time such as 3d, 90m, yesterday, or 2026-12-28)\n");
    CHECK(text(history, { "one", "--raw" }).ends_with("| one alpha\n      raw: um one alpha\n") && !text(history, { "three", "--raw" }).contains("raw:") && !text(history, { "one" }).contains("raw:"));
    CHECK(text(history, { "one", "--raw", "--json" }).ends_with(R"("text":"one alpha","raw_text":"um one alpha"}])" "\n") && text(history, { "two", "--raw", "--json" }).ends_with(R"("raw_text":"two alpha"}])" "\n"));
}
TEST("setting") {
    const Home home;
    CHECK_EQ(text(setting, { "haptics" }), "0 haptics=1\n");
    CHECK_EQ(text(setting, { "haptics", "false" }), "0 haptics=0\n");
    CHECK_EQ(text(setting, { "haptics" }), "0 haptics=0\n");
    CHECK_EQ(text(setting, { "nothing" }), "0 nothing=(unset)\n");
    CHECK(text(setting, { "haptics", "maybe" }).starts_with("1 error: "));
    CHECK(text(setting, { "nothing", "1" }).starts_with("1 error: "));
    CHECK_EQ(text(setting, { "haptics", "1", "2" }), "2 error: unknown argument '2' (try --help)\n");
    CHECK_EQ(text(setting, { "onboarding_done", "yes" }), "0 onboarding_done=1\n");  // The names of Hex 4.
    CHECK_EQ(text(setting, { "scope_style", "silk" }), "0 scope_style=silk-braid\n");
    CHECK_EQ(text(setting, { "extra_dictation_hotkeys", "fn custom:auto:Key119" }), "0 extra_dictation_hotkeys=fn custom:auto:End\n");
    CHECK_EQ(text(setting, { "extra_dictation_hotkeys", "right-option" }), "1 error: right-option conflicts with Primary shortcut\n");
    CHECK_EQ(text(setting, { "extra_dictation_hotkeys", "" }), "0 extra_dictation_hotkeys=\n");
    const auto all = text(setting, {});
    CHECK(all.contains("haptics=0\n") && all.contains("\nhistory_retention=forever\n"));
}

TEST("the speech model gets the language and the words of the user") {
    const Settings s{ .model_lang = "tr", .vocabulary = { { "OpenCode", { "open code" } } } };
    const auto     o = speech_options({ .path = "/models/my-model.gguf" }, s);
    CHECK(o.language == "tr" && o.vocabulary.size() == 1 && o.vocabulary[0].text == "OpenCode");
    CHECK_EQ(speech_options({ .path = "/models/parakeet-unified-en-0.6b-Q8_0.gguf" }, s).language, "en");
    CHECK(speech_options({ .path = "/models/my-model.gguf" }, {}).vocabulary.empty());
}

TEST("requests to the app") {
    const Home        home;
    const std::string path = data_path("ctl.sock");
    // The answers come from the main loop, so the commands run on another thread.
    const auto ask = [](Words words) {
        auto result = std::async(std::launch::async, [words] { return text(control, words); });
        CHECK(run_until([&] { return result.wait_for(0s) == std::future_status::ready; }));
        return result.get();
    };
    CHECK_EQ(ask({ "state" }), std::format("1 error: Cex is not running ({})\n", path));
    CHECK_EQ(ask({}), "2 error: expected <command>, for example: cex ctl state\n");
    CHECK_EQ(ask({ "--timeout", "-1", "state" }), "2 error: invalid --timeout '-1' (expected a number of seconds)\n");

    int      reloads = 0;
    Commands commands;
    commands.on("reload", [&] { return ++reloads, Reply("ok"); });
    commands.on("say", [](std::string words) { return Reply(words + "\n"); });
    commands.on("screenshot", [](std::string words) { return Reply(words); });
    commands.on("fail", []() -> Reply { return fail("no reason"); });
    commands.on("shader-status", [](std::string words) { return Reply("HUD status=" + words); });
    commands.on("sleep", []() -> Task<Reply> { return [] -> Task<Reply> { co_return co_await sleep(3s), "late"; }(); });
    auto server = ControlServer::open(path);
    if (CHECK(server.has_value())) server->serve(commands);
    CHECK_EQ(ask({ "say", "err", "on the side" }), "0 err on the side\n");
    CHECK_EQ(ask({ "--socket", path, "fail" }), "1 error: no reason\n");
    CHECK_EQ(ask({ "nothing" }), "1 error: unknown command (fail|reload|say|screenshot|shader-status|sleep)\n");
    CHECK_EQ(ask({ "screenshot", "/a.png" }), "0 /a.png\n");
    CHECK_EQ(ask({ "screenshot", "a.png" }), std::format("0 {}\n", full_path("a.png")));  // The app has another folder.
    CHECK_EQ(ask({ "shader-status", "ok" }), "0 HUD status=ok\n");
    CHECK_EQ(ask({ "shader-status", "error" }), "1 HUD status=error\n");
    CHECK_EQ(ask({ "--timeout", "0", "sleep" }), std::format("1 error: Cex did not answer ({})\n", path));

    auto told = std::async(std::launch::async, tell_app);
    CHECK(run_until([&] { return told.wait_for(0s) == std::future_status::ready; }) && reloads == 1);
}

TEST("the default model") {
    const Home        home;
    const std::string hex = home.dir / "hex", kParakeet = "parakeet-unified-en-0.6b-Q8_0.gguf";
    ::setenv("HEX_APPLICATION_SUPPORT_DIR", hex.c_str(), 1);
    ::unsetenv("CEX_MODEL");
    const auto put = [](const std::string & path) {
        CHECK(make_folders(folder_of(path)) && write_file(path, "x"));
        return path;
    };
    CHECK_EQ(default_model({}), data_path("models/" + kParakeet));  // The error message names this file.
    put(hex + "/models/silero-vad.gguf");
    const auto other = put(hex + "/models/whisper-small.gguf");
    CHECK_EQ(default_model({}), other);
    const auto parakeet = put(hex + "/models/" + kParakeet);
    CHECK_EQ(default_model({}), parakeet);
    const auto own = put(data_path("models/" + kParakeet));
    CHECK_EQ(default_model({}), own);
    CHECK_EQ(default_model({ .model_path = other }), other);
    CHECK_EQ(default_model({ .model_path = "/gone.gguf" }), own);
    ::setenv("CEX_MODEL", "/mine.gguf", 1);
    CHECK_EQ(default_model({ .model_path = other }), "/mine.gguf");
    ::unsetenv("CEX_MODEL");
}
TEST("the options of the model") {
    const auto options = [](Words words, const Settings & settings) {
        Args       args(words);
        const auto o = load_options(args, settings);
        return std::format("{} {}", o.path, o.gpu ? "gpu" : "cpu");
    };
    CHECK_EQ(options({ "--model", "/a.gguf" }, {}), "/a.gguf gpu");
    CHECK_EQ(options({ "--cpu", "--model", "/a.gguf" }, {}), "/a.gguf cpu");
    CHECK_EQ(options({ "--model", "/a.gguf" }, { .compute_device = Device::cpu }), "/a.gguf cpu");
}
TEST("prints a transcript with the rules of the user") {
    Settings s;
    s.replacements.push_back({ .find = "hex three", .with = "Hex 3" });
    const Transcript t{ .text = "use hex three", .audio_ms = 1500, .load_ms = 29.5, .run_ms = 14, .encode_ms = 10, .decode_ms = 3 };
    CHECK_EQ(text(print_transcript(t, s, false)), "0 Use Hex 3\n");
    CHECK_EQ(text(print_transcript(t, s, true)), "0 {\"text\":\"Use Hex 3\",\"audio_ms\":1500,\"load_ms\":29.5,\"run_ms\":14,\"encode_ms\":10,\"decode_ms\":3}\n");
}

}  // namespace cex::cli
