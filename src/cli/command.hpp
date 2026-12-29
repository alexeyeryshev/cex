// The command line has two programs. `cex` has the commands that must start in 2 ms: the history, a short dictation, the
// settings, and the requests to the app. For all others it becomes `cex-tools`, which needs more libraries (src/tools).
//
//     constexpr Command kCommands[] = { { "history|--history", "[QUERY]", "Search the dictations", history } };
//     finish(run(kCommands, words, [&](auto &) { return become("cex-tools", words); }));
#pragma once
#include "../asr/engine.hpp"
#include "../base/args.hpp"
#include "../base/version.hpp"
#include "../store/settings.hpp"

namespace cex::cli {

struct Command {
    std::string_view names;  // "history|--history": the name, and the option of Hex 4.
    std::string_view words, help;
    CommandResult (*run)(Args &);
    bool own_help = false;  // The command explains its words itself.
};
// Runs the command that is in `words`, or `other` if there is none or if the user wants the help.
// All commands have two options: `--db PATH` selects the data folder, and `--verbose` or `-v` prints the log.
CommandResult run(std::span<const Command> commands, CommandWords words, const Fn<CommandResult(Args &)> & other);
inline bool wants_help(const Args & args) { return args.given("--help") || args.given("-h"); }
// Prints the result and ends the program.
[[noreturn]] void finish(const CommandResult & r);
// Continues as another program of the app, for example "cex-app", or as the program with this path. Returns only an error.
CommandResult become(std::string_view program, std::span<const std::string_view> words);

// --- For the commands ---

inline CommandResult wrong(std::string_view why) { return { 2, {}, std::format("error: {}\n", why) }; }  // The words are wrong.
inline CommandResult failed(const Error & error) { return { 1, {}, std::format("error: {}\n", error.message) }; }
template <class... A> CommandResult failed(std::format_string<A...> f, A &&... a) { return failed(Error{ std::format(f, std::forward<A>(a)...) }); }
template <class... A> CommandResult say(std::format_string<A...> f, A &&... a) { return { 0, std::format(f, std::forward<A>(a)...) + '\n', {} }; }

// Writes at once, for a command that takes a long time. 1 is the output, and 2 is for errors.
void write_text(int fd, std::string_view text);
std::string full_path(std::string_view path);  // From the working folder.
// The running app reads the settings and the history again.
void tell_app();
// $CEX_MODEL, the model that the user selected in the app, or the first model on this Mac.
std::string default_model(const Settings & settings);
// `--model PATH` and `--cpu`.
LoadOptions load_options(Args & args, const Settings & settings);
// The language and the words of the user, as in the app.
SpeechOptions speech_options(const LoadOptions & model, const Settings & settings);
// The text with the rules of the user, or all values as JSON.
CommandResult print_transcript(const Transcript & t, const Settings & settings, bool json);

// --- The commands of `cex` ---

CommandResult history(Args & args);
CommandResult remove_dictation(Args & args);  // `--delete ID` without `--history`.
CommandResult setting(Args & args);
CommandResult transcribe_short(Args & args);  // A recording of Cex of at most two minutes. `cex-tools` takes all other files.
CommandResult control(Args & args);           // A request to the running app.

}  // namespace cex::cli
