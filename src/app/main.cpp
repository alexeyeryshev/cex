// The menu-bar app.
#include "pictures.hpp"

#include <print>

using namespace cex;

namespace {

constexpr std::string_view kHelp = R"(Cex: the menu-bar app

Usage: cex-app [--open-settings] [--hidden] [--no-model] [--no-hotkey]
  --open-settings   Open the settings window
  --hidden          Open no window at the start
  --no-model        Do not load the speech models
  --no-hotkey       Do not listen to the keyboard

Usage: cex-app --headless-render PNG [PAGE|hud] [--light] [--theme holy|standard|blood] [--size WxH] [--pointer X,Y] [--press LABEL] [--type TEXT]
                                     [--mode M] [--level 0..100] [--text TEXT] [--message TEXT] [--scope STYLE]
       cex-app --headless-record FOLDER [--scene NAME] [--frames N] [--fps N] [--light]
  Draw the app into pictures, with sample data and without a window

The program `cex` has the commands for a terminal.
)";

// One app runs at a time, because the event tap and the files belong to it. The other one shows its window instead.
int show_running_app(const std::string & socket) {
    const bool shown = ask_app(socket, "settings", 500ms).kind == Answer::ok;
    std::println(stderr, "Cex is already running{}", shown ? "; opened Settings." : " (did not respond to focus request).");
    return shown ? 0 : 1;
}

}  // namespace

int main(int argc, char ** argv) {
    const std::vector<std::string_view> words(argv + std::min(argc, 1), argv + argc);
    if (!words.empty() && words[0].starts_with("--headless-")) {
        Process    process;
        const auto done = draw_pictures(process, words);
        std::print("{}", done.out);
        std::print(stderr, "{}", done.err);
        return done.code;
    }
    AppOptions options;
    for (const std::string_view word : words) {
        if (word == "--open-settings") options.open_settings = true;
        else if (word == "--hidden") options.hidden = true;
        else if (word == "--no-model") options.no_model = true;
        else if (word == "--no-hotkey") options.no_hotkey = true;
        else if (word == "--version") return std::println("cex-app {}", app_version()), 0;
        else return std::print(word == "--help" ? stdout : stderr, "{}", kHelp), word == "--help" ? 0 : 2;
    }
    const std::string socket = data_path("ctl.sock");
    Commands          commands;
    auto              server = ControlServer::open(socket);
    if (!server && ask_app(socket, "state", 500ms).kind != Answer::no_app) return show_running_app(socket);

    Process            process;
    std::optional<App> app(std::in_place, process, commands, options);
    const auto         ended = app->ended.connect([&] {
        app.reset();
        server = fail("closed");
        Process::finish();
    });
    // From the main loop: the app has its commands, and it can end in the right way, before a client gets an answer.
    on_main([&] {
        if (server) server->serve(commands);
    });
    process.run();
}
