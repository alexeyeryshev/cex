#include "tools.hpp"

#include "../base/paths.hpp"
#include "../net/store_commands.hpp"

namespace cex::cli {
namespace {

// Hex 4 uses the options for the shortcut and for the style in one run. Cex saves them, because the app reads its settings.
CommandResult open_app(Args & args) {
    const std::pair<std::string_view, std::optional<std::string_view>> changes[] = { { "hotkey", args.value("--hotkey") }, { "scope", args.value("--scope") } };
    const auto                                                         rest      = args.rest();
    if (const auto why = args.mistake()) return wrong(*why);
    SettingsStore settings(data_path("settings.json"));
    for (const auto & [key, value] : changes)
        if (value)
            if (const auto now = change_setting(settings, key, *value); !now) return wrong(now.error().message);
    return become("cex-app", rest);
}
CommandResult draw(std::string_view option, Args & args) {
    auto words = args.rest();
    words.insert(words.begin(), option);
    return become("cex-app", words);
}

constexpr Command kCommands[] = {
    { "transcribe", "FILE [--json] [--lang CODE] [--cpu] [--model PATH]", "Print the text of an audio or video file", transcribe },
    { "--transcribe-wav", "FILE [--lang CODE] [--stream] [--cpu] [--save-wav FILE]", "The same with the time of each step. With --db, also add it to the history", transcribe_wav },
    { "--voice-pcm", "MODE [--cpu]", "s16le 16 kHz mono stdin → NDJSON (standby, board, dictation, opencode or tagged focus)", voice_pcm },
    { "history|--history", "[QUERY] [--since TIME] [--until TIME] [--app NAME] [--limit N] [--oldest-first] [--raw] [--json] [--delete ID]", "Search or delete dictations. Each word matches the start of a word", history },
    { "setting|--setting", "[KEY [VALUE]]", "Read or write a setting", setting },
    { "vocab|vocabulary", "<list|add|remove|add-cmd|export-csv|import-csv|export-hexwords|import-hexwords>", "Words for the speech model, and spoken commands", vocab },
    { "modes", "<list|match|set-style|cycle-style|preview>", "Dictation modes for apps and websites", modes },
    { "import-hex|--import-hex", "[DIR] [--dry-run]", "Read-only import of the settings and the history of Hex", import_hex },
    { "meetings|--meetings", "<list|show|search|copy-last|transcribe-tracks|import|import-hex|speaker|rename|delete|prompt>", "Recorded meetings. list also has --since TIME and --until TIME", meetings, true },
    { "mcp|--mcp", "[--meetings-dir PATH]", "Run the meetings MCP server over stdio", mcp, true },
    { "scripts|--commands", "<status|list|test|init|approve> [--dir DIR]", "cex.config.ts scripting & transforms", scripts, true },
    { "router|--router", "<status|sessions|config|set|decide|send|retries|retry-all|undo|learn|refuse>", "Send annotations to OpenCode", router, true },
    { "annotate|--annotate", "<list|show|summary|validate|set-dest|prune|receipt|verify-receipt|seek>", "Annotations on the disk", annotate, true },
    { "api", "<capabilities|history-json|meetings-json|update-check>", "The answers of the local API", api },
    { "status", "[--json]", "What the app does now, with its model, its permissions, and its memory", app_status },
    { "start", "", "Start the app, and wait until it answers", app_start },
    { "quit", "[--force]", "End the app. A dictation or a meeting needs --force", app_quit },
    { "restart", "[--force]", "End the app and start it again", app_restart },
    { "paste-last", "", "Paste the last dictation into the app in front", paste_last },
    { "launch-at-login", "[on|off]", "Show or change if the app starts at login", launch_at_login },
    { "logs", "[-f] [--last 1h]", "The messages of the app in the log of macOS. -f waits for new ones", app_logs },
    { "ctl", "[--socket PATH] [--timeout SECONDS] COMMAND", "Send a command to the running app: cex ctl state", control },
    { "--headless-daemon", "--socket PATH [--preload] [--cpu]", "Speech and history over a control socket, without the app", headless_daemon },
    { "app", "[--open-settings] [--hidden] [--no-model] [--no-hotkey] [--hotkey PRESET] [--scope STYLE]", "Run the menu-bar app. The last two options change the settings", open_app },
    { "--headless-render", "PNG [PAGE|hud] [--light]", "Draw a page or the HUD into a picture, without a window", [](Args & a) { return draw("--headless-render", a); } },
    { "--headless-record", "FOLDER [--scene NAME] [--frames N]", "The same for each frame of a scene", [](Args & a) { return draw("--headless-record", a); } },
};
// These start the app also without the word "app".
constexpr std::string_view kAppOptions[] = { "--open-settings", "--hidden", "--no-model", "--no-hotkey", "--hotkey", "--scope" };

std::string help() {
    constexpr size_t kColumn = 50;
    std::string      text = std::format("Cex {} — native voice dictation in C++\n\nUsage:\n", kVersion), old;
    for (const Command & c : kCommands) {
        const auto names = split(c.names, '|');
        const auto usage = std::format("  cex {} {}", names[0], c.words);
        text += usage.size() < kColumn ? std::format("{:<{}}{}\n", usage, kColumn, c.help) : std::format("{}\n{:{}}{}\n", usage, "", kColumn, c.help);
        if (names.size() > 1 && names[1].starts_with("--")) (old += ' ') += names[1];
    }
    text += "  cex --version | --help\n\n";
    text += "All commands accept --db PATH (the data folder, or a file in it) and --verbose or -v.\nThe options of Hex 4 also work:" + old + "\n";
    return text;
}

// There is no name of a command, or the user wants the help.
CommandResult others(Args & args) {
    const auto mistake = args.mistake();
    if (!mistake || wants_help(args)) return { 0, help(), {} };
    return std::ranges::any_of(kAppOptions, [&](auto option) { return args.given(option); }) ? open_app(args) : wrong(*mistake);
}

}  // namespace

CommandResult run_tool(CommandWords words) { return run(kCommands, words, others); }

}  // namespace cex::cli
