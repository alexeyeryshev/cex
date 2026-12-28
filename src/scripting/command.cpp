#include "command.hpp"

#include "../base/files.hpp"
#include "../text/pipeline.hpp"
#include "config.hpp"
#include "scripting.hpp"

namespace cex {
namespace {

// Writes the types and the settings for an editor, and the first config. Never changes a file of the user.
Result<bool> write_first_config(const std::string & folder) {
    const bool is_new = find_configs(folder).empty();
    if (auto ok = make_folders(folder); !ok) return std::unexpected(ok.error());
    for (const std::string name : { "cex.d.ts", "tsconfig.json", "cex.config.ts" }) {
        const auto path = std::format("{}/{}", folder, name);
        if (file_exists(path) || (name == "cex.config.ts" && !is_new)) continue;
        const auto text = read_file(resource_path("scripting/" + name));
        if (auto ok = text ? write_file(path, *text) : std::unexpected(text.error()); !ok) return std::unexpected(ok.error());
    }
    return is_new;
}

std::string text_of(const ScriptAction & action) {
    if (action.kind != ScriptAction::Kind::press) return std::format("{}({})", name_of(action.kind), action.value);
    return std::format("press(key={}, mods=[{}], repeat={})", action.value, join(action.modifiers, ","), action.repeat);
}

}  // namespace

CommandResult script_command(CommandWords words) {
    std::string                   folder = script_folder();
    const std::string             trust  = data_path("transform-trust.json");
    ScriptContext                 context;
    bool                          is_command = false;
    std::vector<std::string_view> args;  // Without the options.
    for (size_t i = 0; i < words.size(); ++i) {
        const bool has_value = i + 1 < words.size();
        if (words[i] == "--command") is_command = true;
        else if (words[i] == "--dir" && has_value) folder = words[++i];
        else if (words[i] == "--app" && has_value) context.application = words[++i];
        else if (words[i] == "--url" && has_value) context.browser_url = words[++i];
        else args.push_back(words[i]);
    }
    context.browser_host = host_of(context.browser_url);
    const auto    name   = args.empty() ? "status" : args[0];
    const auto    refuse = [](int code, std::string_view text) { return CommandResult{ code, "", std::format("{}\n", text) }; };
    CommandResult r;
    const auto    say = [&]<class... A>(std::format_string<A...> f, A &&... a) { std::format_to(std::back_inserter(r.out), f, std::forward<A>(a)...), r.out += '\n'; };

    if (name == "init") {
        const auto is_new = write_first_config(folder);
        if (!is_new) return refuse(1, "error: " + is_new.error().message);
        *is_new ? say("initialized {}/cex.config.ts", folder) : say("kept existing config in {}", folder);
        return r;
    }
    Scripting scripts({ .folder = folder, .trust_file = trust, .watch = false });
    if (name == "test" && is_command) {
        if (args.size() < 2) return refuse(2, "usage: cex --commands test --command PHRASE [--app APP] [--url URL] [--dir DIR]");
        const auto match = wait_for(scripts.match_command(std::string(args[1]), context));
        if (!match) return refuse(1, "error: " + match.error().message);
        say("matched: {}", match->command.empty() ? "false" : match->command);
        for (const auto & action : match->actions) say("  action: {}", text_of(action));
        return r;
    }
    if (name == "test") {
        if (args.size() < 3) return refuse(2, "usage: cex --commands test TRANSFORM_ID TEXT [--app APP] [--url URL] [--dir DIR]");
        const auto print = scripts.failed.connect([&](const std::string & id, const Error & error) { r.err += std::format("[cex:script] transform '{}' failed: {}\n", id, error.message); });
        say("{}", wait_for(scripts.transform(std::string(args[1]), std::string(args[2]), context)));
        return r;
    }
    if (name != "status" && name != "list" && name != "approve")
        return refuse(2, std::format("error: unknown --commands subcommand '{}' (expected status|list|test|init|approve)", name));

    const auto status = wait_for(scripts.status());
    if (name == "approve") {
        if (!status.fetch && !status.exec) return say("config does not request fetch or node:child_process"), r;
        if (const auto ok = scripts.approve(status.hash); !ok) return refuse(1, "error: " + ok.error().message);
        return say("approved {} -> {}", status.hash, trust), r;
    }
    if (name == "list") {
        say("Transformations:");
        for (const auto & own : built_in_transformations()) say("  {} (built-in) - {}", own.id, own.name);
        for (const auto & own : status.transformations) say("  {} (custom) - {}", own.id, own.name);
        if (!status.commands.empty()) say("Commands:");
        for (const auto & command : status.commands) say("  {}: {}", command.id, join(command.phrases, " | "));
    } else {
        say("state: {}", !status.entry.empty() ? "active" : status.error.empty() ? "notConfigured" : "error");
        say("dir: {}", folder);
        if (!status.entry.empty()) say("config: {} (gen {})", status.entry, status.generation);
        say("transformations: {} custom, {} built-in", status.transformations.size(), built_in_transformations().size());
        say("commands: {}", status.commands.size());
        if (status.fetch || status.exec)
            say("permissions: {} (fetch={}, exec={}, hash={})", status.approved ? "approved" : "needs approval", status.fetch, status.exec, status.hash);
        if (!status.error.empty()) say("error: {}", status.error);
    }
    r.code = status.error.empty() ? 0 : 1;
    return r;
}

}  // namespace cex
