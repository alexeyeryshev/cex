// "Release v1", the update protocol of Hex. A server has one small JSON file for each channel, URL/APP/ARTIFACT/CHANNEL.json.
// The file names the current version and its archive for each kind of computer. This module part has no I/O.
//
//     const Decision d = decide(feed, manifest_text, { .version = "0.2.0", .bucket = 42 });
//     if (d.action == Decision::install) fetch(d.archive.url);
//
// A manifest cannot name another server. Versions have no order here, so a server can also go back to an older version.
#pragma once
#include "../base/core.hpp"

#include <compare>

namespace cex::release {

enum class Fault : uint8_t { malformed, wrong_target, download, size, digest, archive, path, link, bundle_id, version, signature, io, stale, swap, rollback };
template <class T = void> using Checked = std::expected<T, Fault>;

// Where the updates of an app come from. An app without a `url` never looks for updates.
struct Feed {
    std::string url;                                    // "https://example.com/release"
    std::string app = "cex", artifact = "desktop", channel = "beta", target = "macos-arm64";
    std::string bundle = "Cex.app", bundle_id = "local.cex";
    std::string requirement;                            // The rule for the code signature. See `notarized`.
    uint64_t    max_archive = 200 << 20;
    bool        loopback    = false;                    // Also accept http:// to this Mac, for tests.
};
// The rule for an app that comes from a Developer ID team, and that Apple notarized.
Checked<std::string> notarized(std::string_view bundle_id, std::string_view team);

struct Server {
    std::string origin, path;  // "https://example.com" and "/release"
};
Checked<Server>      check(const Feed & feed);  // Checks all values of the feed.
Checked<std::string> manifest_url(const Feed & feed);

struct Archive {
    std::string url;
    uint64_t    size = 0;
    std::string sha256;
};
// What the app knows about itself. Nothing of this goes to the server.
struct Install {
    std::string                version, distribution = "direct";  // Or a package manager, for example "brew".
    int                        bucket = 0;                        // 0 to 99. A release for 25 % of the users is for the buckets below 25.
    std::optional<std::string> sha256, channel;
};
struct Decision {
    enum Action : uint8_t { reject, none, install, notify } action = reject;
    std::string_view           reason;  // For example "update", "required", or "rollout_deferred".
    std::string                version;
    Archive                    archive;       // For `install`.
    std::string                distribution;  // For `notify`: a package manager installs the update, so the app only shows this.
    std::optional<std::string> command, notes_url;
};
Decision decide(const Feed & feed, std::string_view manifest, const Install & me);

bool is_name(std::string_view s);     // "cex", "beta"
bool is_version(std::string_view s);  // SemVer without build data.
// The order of two versions, for a check without a server. Accepts also "v1.2". Nothing if one of them is not a version.
std::optional<std::strong_ordering> compare_versions(std::string_view a, std::string_view b);

}  // namespace cex::release

namespace cex {
template <> inline constexpr auto kNames<release::Fault> = names<release::Fault>({
    { release::Fault::malformed, "malformed configuration or manifest" },
    { release::Fault::wrong_target, "update does not match configured app, artifact, or target" },
    { release::Fault::download, "failed to download update" },
    { release::Fault::size, "update size did not match expected bounds" },
    { release::Fault::digest, "update SHA-256 digest mismatch" },
    { release::Fault::archive, "invalid or unsupported update archive" },
    { release::Fault::path, "invalid or unsafe file path" },
    { release::Fault::link, "unsafe symbolic link inside update bundle" },
    { release::Fault::bundle_id, "bundle identifier missing or mismatched" },
    { release::Fault::version, "bundle version missing or mismatched" },
    { release::Fault::signature, "bundle signature verification failed" },
    { release::Fault::io, "filesystem I/O error" },
    { release::Fault::stale, "staged or installed bundle changed unexpectedly" },
    { release::Fault::swap, "atomic bundle swap failed" },
    { release::Fault::rollback, "atomic rollback could not be confirmed; retain stage directory" },
});
}  // namespace cex
