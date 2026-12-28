#include "folder.hpp"

#include "../net/private_file.hpp"
#include "summary.hpp"

#include <cstdlib>
#include <set>
#include <sys/stat.h>

namespace cex::annotate {
namespace {

constexpr std::string_view kSuffix = ".hexannotation", kManifest = "annotation.json", kOldManifest = "scrawl.json";

bool        is_link(const std::string & path) { return file_info(path).value_or(FileInfo{}).link; }
std::string join_path(std::string_view dir, std::string_view name) { return std::format("{}{}{}", dir, dir.ends_with('/') ? "" : "/", name); }
std::string strip(std::string_view dir) {
    while (dir.size() > 1 && dir.ends_with('/')) dir.remove_suffix(1);
    return std::string(dir);
}

// The name of the file that describes the annotation. Old versions wrote folders with another name and another file.
std::string_view manifest_of(const std::string & dir) {
    if (dir.ends_with(kSuffix)) return kManifest;
    return dir.ends_with(".scrawl") || (!file_exists(join_path(dir, kManifest)) && file_exists(join_path(dir, kOldManifest))) ? kOldManifest : kManifest;
}

bool paths_are_safe(const Annotation & a) {
    std::vector<std::string_view> all{ a.video, a.audio, a.contact_sheet };
    all.append_range(a.clean_frames);
    for (const Keyframe & k : a.keyframes) all.push_back(k.file), all.push_back(k.clean_file);
    for (const Mark & m : a.marks) all.push_back(m.frame);
    return std::ranges::all_of(all, [](std::string_view p) { return p.empty() || safe_path(p); });
}

// Reads a file of the package. A link must not lead out of the folder.
Result<std::string> read_inside(const std::string & dir, std::string_view name, size_t max) {
    const std::string path = join_path(dir, name);
    if (!safe_path(name) || real_path(path) != path) return fail("{} is not inside {}", name, dir);
    return read_private(path, max);
}

}  // namespace

std::string new_folder_name(int64_t created_ms) {
    std::array<uint64_t, 2> random{};
    ::arc4random_buf(random.data(), sizeof random);
    return std::format("{}-{:016x}{:016x}{}", created_ms, random[0], random[1], kSuffix);
}

bool safe_path(std::string_view path) {
    return std::ranges::all_of(split(path, '/'), [](std::string_view part) {
        return !part.empty() && part != "." && part != ".." && part.find_first_of(std::string_view("\\:\t\r\n\0", 6)) == part.npos;
    });
}

Result<> publish(const std::string & folder, const Package & package) {
    if (folder.empty()) return fail("annotation directory is empty");
    const std::string dir = strip(folder);
    if (is_link(dir)) return fail("annotation directory cannot be a symlink");
    if (!make_folders(dir)) return fail("could not create annotation directory");
    if (!write_private(join_path(dir, kManifest), to_json(package))) return fail("could not write annotation manifest");
    return {};
}

Result<Package> read_folder(const std::string & folder) {
    if (folder.empty()) return fail("annotation directory is empty");
    const std::string dir = strip(folder), path = join_path(dir, manifest_of(dir));
    if (is_link(dir)) return fail("annotation directory cannot be a symlink");
    const auto info = file_info(path);
    if (!info) return fail("annotation manifest not found");
    if (info->link) return fail("annotation manifest cannot be a symlink");
    if (info->folder) return fail("annotation manifest is not a regular file");
    if (static_cast<size_t>(info->size) > kMaxManifest) return fail("annotation manifest exceeds 64 MiB limit");
    const auto text = read_private(path, kMaxManifest);
    if (!text) return fail("could not read annotation manifest");
    if (!valid_utf8(*text)) return fail("annotation manifest is not UTF-8");
    auto package = parse_package(*text);
    if (!package) return package;
    if (package->annotation.version != 1) return fail("unsupported annotation version");
    if (trim(package->annotation.id).empty()) return fail("annotation id is missing");
    if (!paths_are_safe(package->annotation)) return fail("invalid asset path");
    return package;
}

std::vector<Found> find_annotations(const std::string & root) {
    std::vector<Found> all;
    for (const FileInfo & f : list_folder(root)) {
        if (!f.folder || f.link || f.name.starts_with('.')) continue;
        const std::string dir     = join_path(root, f.name);
        const auto        package = read_folder(dir);
        if (!package) continue;
        const Annotation &     a = package->annotation;
        const std::string_view words = a.transcript ? trim(a.transcript->text) : "", title = trim(a.target.title);
        all.push_back({ .id = a.id, .dir = dir, .summary = std::string(!words.empty() ? words : !title.empty() ? title : trim(a.target.app)), .contact_sheet = a.contact_sheet,
                        .destination = a.destination ? a.destination->title : "", .created_ms = a.created_at_ms, .duration_ms = a.duration_ms, .legacy = manifest_of(dir) == kOldManifest,
                        .has_video = !a.video.empty(), .has_audio = !a.audio.empty(), .pinned = a.pinned || file_exists(join_path(dir, ".pinned")) });
    }
    // A copy of an old annotation in the new form wins.
    std::ranges::stable_sort(all, {}, [](const Found & f) { return std::pair(f.legacy, std::string_view(f.dir)); });
    std::set<std::string> seen;
    std::erase_if(all, [&](const Found & f) { return !seen.insert(f.id).second; });
    std::ranges::stable_sort(all, [](const Found & a, const Found & b) { return std::pair(b.created_ms, std::string_view(a.dir)) < std::pair(a.created_ms, std::string_view(b.dir)); });
    return all;
}

const Found * pick(std::span<const Found> list, std::string_view id) {
    id = trim(id);
    if (list.empty()) return nullptr;
    if (id.empty() || id == "latest") return &list[0];
    if (const auto same = std::ranges::find(list, id, &Found::id); same != list.end()) return &*same;
    const auto starts = [&](const Found & f) { return f.id.starts_with(id); };
    return std::ranges::count_if(list, starts) == 1 ? &*std::ranges::find_if(list, starts) : nullptr;
}

Expired expired(std::span<const Found> list, int64_t now_ms, int64_t media_days, int64_t folder_days) {
    Expired out;
    for (const Found & f : list) {
        const int64_t days = (now_ms - f.created_ms) / 86'400'000;
        if (f.legacy || f.pinned || now_ms <= f.created_ms) continue;
        if (folder_days > 0 && days >= folder_days) {
            out.folders.push_back(f.dir);
        } else if (media_days > 0 && days >= media_days) {
            if (f.has_video) out.media.push_back(join_path(f.dir, "recording.mp4"));
            if (f.has_audio) out.media.push_back(join_path(f.dir, "audio.wav"));
        }
    }
    return out;
}

Result<router::Parcel> read_parcel(const std::string & folder) {
    const auto package = read_folder(folder);
    if (!package) return fail("{}", package.error().message);
    const Annotation & a   = package->annotation;
    const std::string  dir = real_path(folder);
    router::Parcel     p{ .dir = dir, .id = a.id, .summary = read_inside(dir, "summary.md", 1 << 20).value_or(""), .sheet_name = a.contact_sheet, .sheet = {},
                          .created_ms = a.created_at_ms, .duration_ms = a.duration_ms };
    if (trim(p.summary).empty() || !valid_utf8(p.summary)) p.summary = summary(a, dir);
    if (!a.contact_sheet.empty()) p.sheet = read_inside(dir, a.contact_sheet, router::kMaxSheet).value_or("");
    if (p.sheet.empty()) p.sheet_name.clear();
    return p;
}

router::Context context_of(const Target & t, std::string_view home) {
    const auto      text = [](const std::string & s) { return std::string(trim(s)); };
    router::Context c{ .app = text(t.app), .bundle_id = text(t.bundle_id), .window_title = text(t.title), .url = text(t.url), .cwd = {}, .alias = {} };
    if (c.bundle_id.empty()) c.bundle_id = c.app;
    if (c.app.empty()) c.app = c.bundle_id;
    c.cwd = router::terminal_folder(c.app, c.bundle_id, c.window_title, home);
    return c;
}

}  // namespace cex::annotate
