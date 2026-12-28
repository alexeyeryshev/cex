// The folders of the annotations on the disk: `<root>/<time>-<random>.hexannotation`.
//
//     for (const Found & f : find_annotations(root)) ...       // The newest first.
//     Result<Package> package = read_folder(dir);
//     Result<> done = publish(dir, package);                   // `annotation.json` comes last: a folder without it is not complete.
//     Router router({ .read = read_parcel, ... });             // What the router sends.
#pragma once
#include "../router/opencode.hpp"
#include "package.hpp"

namespace cex::annotate {

struct Found {
    std::string id, dir, summary, contact_sheet, destination;
    int64_t     created_ms = 0, duration_ms = 0;
    bool        legacy = false, has_video = false, has_audio = false, pinned = false;
};

std::string        new_folder_name(int64_t created_ms);
bool               safe_path(std::string_view path);  // True if the path stays inside its folder.
Result<>           publish(const std::string & dir, const Package & package);
Result<Package>    read_folder(const std::string & dir);
std::vector<Found> find_annotations(const std::string & root);
const Found *      pick(std::span<const Found> list, std::string_view id);  // "latest", an id, or the start of one id.

// What is too old: the video and the sound go first, and then the complete folder. 0 days means never.
struct Expired {
    std::vector<std::string> media, folders;
};
Expired expired(std::span<const Found> list, int64_t now_ms, int64_t media_days, int64_t folder_days);

Result<router::Parcel> read_parcel(const std::string & dir);
router::Context        context_of(const Target & target, std::string_view home);  // Where the user was, for the rules of the router.

}  // namespace cex::annotate
