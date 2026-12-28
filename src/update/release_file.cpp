// In a file of its own, so that `cex` does not need the libraries of the updater.
#include "../base/files.hpp"
#include "../base/json.hpp"
#include "updater.hpp"

namespace cex {

Result<std::string> check_release_file(const std::string & path, std::string_view current) {
    json::Writer w;
    w.open()("ok", true);
    if (!file_exists(path)) return w("status", "offline")("current_version", current).close().text();
    const auto text = read_file(path, 64 << 10);
    if (!text) return std::unexpected(text.error());
    const auto root = json::parse(*text);
    if (!root) return fail("malformed release manifest");
    if (!root->object()) return fail("release manifest must be an object");
    const json::Value * version = root->find("version"), * channel = root->find("channel");
    if (!version || !version->string()) return fail("manifest missing string version");
    const std::string_view latest = trim(*version->string());
    if (latest.empty()) return fail("manifest version is empty");
    if (channel && !channel->string()) return fail("manifest channel must be a string");
    const auto order = release::compare_versions(latest, current);
    if (!order) return fail("invalid version in manifest or current");
    const std::string_view name = channel ? trim(*channel->string()) : "";
    return w("status", *order > 0 ? "available" : "up_to_date")("current_version", current)("latest_version", latest)("channel", name.empty() ? "stable" : name).close().text();
}

}  // namespace cex
