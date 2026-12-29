// The scripts of the user: a config in TypeScript or JavaScript that changes the text of a dictation, or that connects
// spoken phrases to actions. The config is cex.config.ts in ~/.config/cex; `cex --commands init` writes the first one.
//
//     Scripting scripts;
//     const auto & chain = mode.transform.empty() ? settings->dictation_transform : mode.transform;
//     scripts.prepare(chain);                                             // At the start of a dictation.
//     action.text = co_await scripts.transform(chain, action.text, { .application = target.bundle_id, .browser_host = host });
//
// JavaScriptCore starts when a script must run, and ends 90 seconds after the last use. A user without scripts needs no
// framework, no thread, and no memory for this class. After a change of a file, the config starts again. If it has an
// error, the last good config stays.
//
// A script has no access to files. For the network and for other programs, the user must approve exactly this text:
// `cex --commands approve`. A script that is too slow or does not end stops, and the text stays as it is.
#pragma once
#include "../base/async.hpp"
#include "../base/fields.hpp"
#include "../base/paths.hpp"
#include "../base/signal.hpp"

#include <span>

namespace cex {

// What a script knows about the place of the text. Empty members are not in the JavaScript object.
struct ScriptContext {
    std::string source = "dictation", application, browser_host, browser_url, window_title;
};
template <> inline constexpr auto kFields<ScriptContext> =
    std::tuple{ Field{ "source", &ScriptContext::source }, Sparse{ "application", &ScriptContext::application }, Sparse{ "browserHost", &ScriptContext::browser_host },
                Sparse{ "browserUrl", &ScriptContext::browser_url }, Sparse{ "windowTitle", &ScriptContext::window_title } };

struct ScriptAction {
    enum class Kind : uint8_t { open_url, open_application, open_path, type_text, press } kind = Kind::type_text;
    std::string              value;      // The address, the app, the path, the text, or the key.
    std::vector<std::string> modifiers;  // For a key: "command", "control", "option", "shift".
    int                      repeat = 1;
};
template <> inline constexpr auto kNames<ScriptAction::Kind> =
    names<ScriptAction::Kind>({ { ScriptAction::Kind::open_url, "openUrl" }, { ScriptAction::Kind::open_application, "openApplication" }, { ScriptAction::Kind::open_path, "openPath" },
                                { ScriptAction::Kind::type_text, "typeText" }, { ScriptAction::Kind::press, "press" } });
template <> inline constexpr auto kFields<ScriptAction> = std::tuple{ Field{ "type", &ScriptAction::kind }, Field{ "value", &ScriptAction::value },
                                                                      Field{ "modifiers", &ScriptAction::modifiers }, Field{ "repeat", &ScriptAction::repeat } };
struct ScriptMatch {
    std::string               command;  // Empty if no command has this phrase.
    std::vector<ScriptAction> actions;
};
template <> inline constexpr auto kFields<ScriptMatch> = std::tuple{ Field{ "command", &ScriptMatch::command }, Field{ "actions", &ScriptMatch::actions } };

struct ScriptTransformation {
    std::string id, name;
    int         timeout = 0;  // Milliseconds. 0: the default.
};
struct ScriptCommand {
    std::string              id;
    std::vector<std::string> phrases;
};
template <> inline constexpr auto kFields<ScriptTransformation> =
    std::tuple{ Field{ "id", &ScriptTransformation::id }, Field{ "name", &ScriptTransformation::name }, Field{ "timeout", &ScriptTransformation::timeout } };
template <> inline constexpr auto kFields<ScriptCommand> = std::tuple{ Field{ "id", &ScriptCommand::id }, Field{ "phrases", &ScriptCommand::phrases } };

struct ScriptStatus {
    std::string                       entry;           // "cex.config.ts", or empty if there is no config.
    int                               generation = 0;  // Counts the good configs since the start.
    std::vector<ScriptTransformation> transformations;
    std::vector<ScriptCommand>        commands;
    std::string                       error, hash;
    bool                              fetch = false, exec = false, approved = false;  // The user approves `hash`.
};
template <> inline constexpr auto kFields<ScriptStatus> = std::tuple{ Field{ "transformations", &ScriptStatus::transformations }, Field{ "commands", &ScriptStatus::commands } };

// These transformations need no config.
struct BuiltIn {
    std::string_view id, name;
    std::string (*run)(std::string_view);
};
std::span<const BuiltIn> built_in_transformations();

// $CEX_CONFIG_DIR, $HEX_CONFIG_DIR, or ~/.config/cex. If only ~/.config/hex exists, Cex uses the scripts of Hex.
std::string script_folder();

struct ScriptOptions {
    std::string          folder = script_folder(), trust_file = data_path("transform-trust.json");
    bool                 watch = true;  // Start the config again after a change of a file. A command line does not need that.
    std::chrono::seconds idle  = 90s;   // Then JavaScriptCore ends. Longer than the longest time limit of a transformation.
};

class Scripting : NoCopy {
  public:
    explicit Scripting(ScriptOptions options = {});
    ~Scripting();

    // Runs one transformation or a list such as "lowercase,my-script". A step with an error leaves the text as it is.
    Task<std::string>         transform(std::string chain, std::string text, ScriptContext context);
    Task<Result<ScriptMatch>> match_command(std::string phrase, ScriptContext context);
    // Starts JavaScriptCore early if the chain needs it.
    void prepare(std::string_view chain);

    Task<ScriptStatus> status();
    // Lets the config with this hash use the network and other programs.
    Result<> approve(std::string_view hash);

    // The transformation and its error. Do not write the error to a log: it can contain the text of the user.
    Signal<const std::string &, const Error &> failed;

  private:
    class Worker;
    Later<Result<std::string>> call(const char * event, std::vector<std::string> values);

    std::string             trust_file_;
    SerialQueue             queue_{ "cex.scripting" };
    std::unique_ptr<Worker> worker_;
    Alive                   alive_;
};

}  // namespace cex
