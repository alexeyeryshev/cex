#include "command.hpp"

#include "../base/files.hpp"
#include "../base/paths.hpp"
#include "../models/catalog.hpp"
#include "../models/model_file.hpp"
#include "../net/control.hpp"
#include "../text/pipeline.hpp"
#include "../text/vocabulary.hpp"

#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <unistd.h>

namespace cex::cli {
namespace {

// Hex 4 names its data with the path of the database, and Cex with the folder.
std::string data_folder(std::string_view db) {
    const auto path = full_path(db);
    const auto info = file_info(path);
    return (info && info->folder) || extension(path).empty() ? path : folder_of(path);
}

}  // namespace

CommandResult run(std::span<const Command> commands, CommandWords words, const Fn<CommandResult(Args &)> & other) {
    Args       args(words);
    const auto db      = args.value("--db");
    const bool v       = args.flag("-v");
    const bool verbose = args.flag("--verbose") || v;
    if (!db && args.given("--db")) return wrong("flag --db requires an argument");
    if (db) ::setenv("CEX_HOME", data_folder(*db).c_str(), 1);
    if (verbose) ::setenv("CEX_VERBOSE", "1", 1);

    const auto command = std::ranges::find_if(commands, [&](const Command & c) { return std::ranges::any_of(split(c.names, '|'), [&](auto name) { return args.name(name); }); });
    if (command != commands.end() && (command->own_help || !wants_help(args))) return command->run(args);
    return args.given("--version") || args.given("-V") ? say("cex {}", kVersion) : other(args);
}

void finish(const CommandResult & r) {
    write_text(1, r.out);
    write_text(2, r.err);
    // Without destructors: the kernel frees the speech model faster than an orderly end.
    ::_exit(r.code);
}

CommandResult become(std::string_view program, std::span<const std::string_view> words) {
    std::vector<std::string> copies{ program.starts_with('/') ? std::string(program) : std::format("{}/{}", executable_dir(), program) };
    for (const auto word : words) copies.emplace_back(word);
    std::vector<char *> argv;
    for (std::string & word : copies) argv.push_back(word.data());
    argv.push_back(nullptr);
    ::execv(argv[0], argv.data());
    return failed("cannot start {}: {}", copies[0], std::strerror(errno));
}

void write_text(int fd, std::string_view text) {
    while (!text.empty()) {
        const ssize_t n = ::write(fd, text.data(), text.size());
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return;
        text.remove_prefix(static_cast<size_t>(n));
    }
}

std::string full_path(std::string_view path) {
    char here[PATH_MAX];
    return path.starts_with('/') || !::getcwd(here, sizeof here) ? std::string(path) : std::format("{}/{}", here, path);
}

void tell_app() { (void)ask_app(data_path("ctl.sock"), "reload", 500ms); }

std::string default_model(const Settings & settings) {
    if (auto path = environment("CEX_MODEL"); !path.empty()) return path;
    if (file_exists(settings.model_path)) return settings.model_path;
    const std::string kDefault  = "parakeet-unified-en-0.6b-Q8_0.gguf";
    const std::string folders[] = { data_path("models/"), environment("HEX_APPLICATION_SUPPORT_DIR", support_path("hex")) + "/models/" };
    for (const auto & folder : folders)
        if (file_exists(folder + kDefault)) return folder + kDefault;
    for (const auto & folder : folders)
        for (const FileInfo & f : list_folder(folder))
            if (is_speech_file(f.name)) return folder + f.name;
    return folders[0] + kDefault;
}

LoadOptions load_options(Args & args, const Settings & settings) {
    const auto model = args.value("--model");
    return { .path = model ? std::string(*model) : default_model(settings), .gpu = !args.flag("--cpu") && settings.compute_device != Device::cpu };
}

SpeechOptions speech_options(const LoadOptions & model, const Settings & settings) {
    return { .language = speech_language(file_name(model.path), settings.model_lang), .vocabulary = speech_vocabulary(settings) };
}

CommandResult print_transcript(const Transcript & t, const Settings & settings, bool json) {
    const std::string text = plain_transcript(t.text, settings);
    if (!json) return say("{}", text);
    json::Writer w;
    w.open()("text", text)("audio_ms", t.audio_ms)("load_ms", t.load_ms)("run_ms", t.run_ms)("encode_ms", t.encode_ms)("decode_ms", t.decode_ms);
    return say("{}", w.close().text());
}

}  // namespace cex::cli
