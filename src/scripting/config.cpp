#include "config.hpp"

#include "../base/files.hpp"
#include "../base/json.hpp"
#include "typescript.hpp"

#include <algorithm>
#include <map>

namespace cex {
namespace {

constexpr size_t kMaxFiles = 32, kMaxBytes = 512 << 10;

constexpr std::string_view kEntries[] = { "cex.config.ts", "cex.config.js", "hex.config.ts", "hex.config.js" };
constexpr std::string_view kEndings[] = { ".ts", ".js", ".mts", ".mjs", ".json", "" };

// "lib/cut" for "./cut" in "lib/words.ts". Empty if the path leaves the folder.
std::string resolve(std::string_view from, std::string_view import) {
    std::vector<std::string_view> parts = split(from, '/');
    parts.pop_back();
    for (const auto part : split(import, '/')) {
        if (part == ".." && parts.empty()) return {};
        if (part == "..") parts.pop_back();
        else if (!part.empty() && part != ".") parts.push_back(part);
    }
    return join(parts, "/");
}

}  // namespace

std::vector<std::string> find_configs(const std::string & folder) {
    std::vector<std::string> names;
    for (const auto name : kEntries)
        if (file_exists(std::format("{}/{}", folder, name))) names.emplace_back(name);
    return names;
}

Result<ScriptConfig> read_config(const std::string & folder) {
    const auto path  = [&](std::string_view name) { return std::format("{}/{}", folder, name); };
    auto       names = find_configs(folder);
    if (names.size() > 1) return fail("Error: both {} and {} exist in {}; keep only one", names[0], names[1], folder);

    ScriptConfig config;
    Sha256       hash;
    for (size_t i = 0; i < names.size(); ++i) {
        const auto name = names[i];
        if (i == kMaxFiles) return fail("Error: config imports exceed {} modules", kMaxFiles);
        const auto text = read_file(path(name), kMaxBytes);
        if (!text) return fail("Error: {}", text.error().message);
        if (!valid_utf8(*text)) return fail("Error: {} is not valid UTF-8", name);
        hash.add(name).add({ "\0", 1 }).add(*text).add({ "\0", 1 });

        if (name.ends_with(".json")) {
            if (!json::parse(*text)) return fail("SyntaxError: {}: invalid JSON", name);
            config.files.push_back({ name, std::format("(function (__import, __exports) {{\n__exports.default = JSON.parse({})\n}})", json::quote(*text)), "{}" });
            continue;
        }
        auto module = to_javascript(name, *text);
        if (!module) return std::unexpected(std::move(module.error()));
        json::Writer imports;
        imports.open();
        for (const auto & import : module->imports) {
            const std::string_view plain = std::string_view(import).substr(import.starts_with("node:") ? 5 : 0);
            if (plain == "util" || plain == "child_process" || import == "@cex/commands" || import == "@hex/commands") {
                config.exec |= plain == "child_process";
                imports(import, plain);
                continue;
            }
            if (!import.starts_with("./") && !import.starts_with("../")) return fail("Error: {}: import not allowed: {}", name, import);
            const auto file = resolve(name, import);
            if (file.empty()) return fail("Error: {}: import escapes config folder: {}", name, import);
            const auto ending = std::ranges::find_if(kEndings, [&](auto e) { return file_exists(path(file + std::string(e))); });
            if (ending == std::end(kEndings)) return fail("Error: {}: module not found: {}", name, import);
            const auto found = file + std::string(*ending);
            imports(import, found);
            if (!std::ranges::contains(names, found)) names.push_back(found);
        }
        config.fetch |= module->fetch;
        config.files.push_back({ name, std::move(module->code), imports.close().text() });
    }
    if (!names.empty()) config.hash = hash.finish();
    return config;
}

}  // namespace cex
