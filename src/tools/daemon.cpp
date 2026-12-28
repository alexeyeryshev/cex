// `cex --headless-daemon --socket PATH`: the speech model, the settings, and the history over a control socket, without the
// app. For scripts and benchmarks.
#include "tools.hpp"

#include "../asr/chunks.hpp"
#include "../audio/file.hpp"
#include "../base/paths.hpp"
#include "../net/store_commands.hpp"
#include "../text/pipeline.hpp"

namespace cex::cli {
namespace {

struct Daemon {
    LoadOptions   model;
    SettingsStore settings{ data_path("settings.json") };
    HistoryStore  history{ data_path("history.cexlog"), data_path("recordings") };
    Speech        speech  = Speech();
    std::string   mode    = "listening";
    double        level   = 0.42;

    // The first request loads the model.
    Task<Reply> transcribe(std::string path) {
        if (path.empty()) co_return fail("missing WAV path");
        if (speech.state() == Speech::State::empty || speech.state() == Speech::State::failed) speech.load(model);
        auto pcm = read_audio(path);
        if (!pcm) co_return std::unexpected(pcm.error());
        const auto t = co_await transcribe_long(speech, std::make_shared<const std::vector<float>>(std::move(*pcm)));
        if (!t) co_return std::unexpected(t.error());
        const std::string text = plain_transcript(t->text, *settings);
        (void)history.add({ .created_ms = now_ms(), .audio_ms = static_cast<uint32_t>(t->audio_ms), .asr_ms = static_cast<uint32_t>(t->run_ms), .text = text, .app = "daemon", .raw = t->text,
                            .model = file_name(model.path) });
        co_return std::format("ok {:.0f}ms {}", t->run_ms, text);
    }
};

}  // namespace

CommandResult headless_daemon(Args & args) {
    const auto socket  = args.value("--socket");
    const bool preload = args.flag("--preload");
    Daemon     d{ .model = load_options(args, *SettingsStore(data_path("settings.json"))) };
    if (const auto why = args.mistake()) return wrong(*why);
    if (!socket) return wrong("--headless-daemon requires --socket PATH");

    Commands commands;
    add_store_commands(commands, d.settings, d.history);
    commands.on("state", [&] {
        return Reply(std::format("mode={} scope={} level={} model_loaded={} display=headless", d.mode, name_of(d.settings->scope), d.level, d.speech.state() == Speech::State::ready));
    });
    commands.on("mode", [&](std::string mode) -> Reply {
        if (mode != "hidden" && mode != "listening" && mode != "processing" && mode != "error") return fail("invalid mode (expected hidden|listening|processing|error)");
        return "ok mode=" + (d.mode = std::move(mode));
    });
    commands.on("level", [&](std::string text) -> Reply {
        const auto level = parse_double(text);
        return level ? Reply(std::format("ok level={}", d.level = std::clamp(*level, 0., 1.))) : fail("invalid level (expected float 0.0..1.0)");
    });
    commands.on("transcribe", [&](std::string path) { return d.transcribe(std::move(path)); });
    commands.on("quit", [&] { return on_main(stop_main_loop), Reply("ok quit"); });  // After the answer.

    const auto server = ControlServer::open(std::string(*socket), commands);
    if (!server) return failed("failed to open control socket {}: {}", *socket, server.error().message);
    if (preload) {
        const auto loaded = d.speech.changed.connect(stop_main_loop);
        for (d.speech.load(d.model); d.speech.state() == Speech::State::loading;) run_main_loop();
        if (d.speech.state() == Speech::State::failed) write_text(2, std::format("warning: preload failed: {}\n", d.speech.error()));
    }
    write_text(1, std::format("daemon ready: {}\n", *socket));
    run_main_loop();
    return {};
}

}  // namespace cex::cli
