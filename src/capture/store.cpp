#include "store.hpp"

#include "../base/files.hpp"
#include "../base/paths.hpp"
#include "../base/text.hpp"

#include <algorithm>
#include <sys/stat.h>
#include <unistd.h>

namespace cex {
namespace {

constexpr size_t      kMaxList = 200;
constexpr int64_t     kDay     = 24ll * 3600 * 1000;
constexpr std::string_view kFolders[] = { "screenshots", "screen-recordings", "annotations" };
constexpr std::string_view kWords[]   = { "Screenshot", "Recording", "Annotation" };
constexpr std::string_view kTemporary = "tmp-recordings";

bool belongs(CaptureKind kind, std::string_view name) {
    if (name.contains(".tmp")) return false;
    const auto e = extension(name);
    return kind == CaptureKind::screenshot ? e == "png" || e == "jpg" || e == "jpeg" : e == "mp4" || e == "mov";
}
bool real_folder(const std::string & path) {
    const auto info = file_info(path);
    return info && info->folder && !info->link;
}

}  // namespace

std::string CaptureStore::root() const {
    std::string_view folder = trim(settings_->capture_folder);
    while (folder.size() > 1 && folder.ends_with('/')) folder.remove_suffix(1);
    return folder.empty() ? data_path() : std::string(folder);
}
std::string CaptureStore::folder(CaptureKind kind) const { return root() + "/" + std::string(kFolders[std::to_underlying(kind)]); }

Result<std::string> CaptureStore::new_file(CaptureKind kind, std::string_view extension, int64_t time_ms) const {
    const auto folder = this->folder(kind);
    if (const auto made = make_folders(folder); !made) return std::unexpected(made.error());
    const auto name = format_time(time_ms, "%Y-%m-%d at %H.%M.%S");
    if (name.empty()) return fail("the clock is wrong");
    const auto base = std::format("{}/Cex {} {}", folder, kWords[std::to_underlying(kind)], name);
    for (int n = 1; n < 1000; ++n)
        if (auto path = n == 1 ? std::format("{}.{}", base, extension) : std::format("{} ({}).{}", base, n, extension); !file_info(path)) return path;
    return fail("too many files with the name {}", file_name(base));
}
Result<std::string> CaptureStore::temporary_recording() const {
    const auto folder = data_path(kTemporary);
    if (const auto made = make_folders(folder); !made) return std::unexpected(made.error());
    const auto now = now_ms();
    if (real_folder(folder))
        for (const FileInfo & f : list_folder(folder))
            if (!f.folder && !f.link && f.modified_ms < now - kDay) remove_file(folder + "/" + f.name);
    return std::format("{}/Cex Recording {}-{}.mp4", folder, format_time(now, "%Y-%m-%d at %H.%M.%S"), getpid());
}

const std::vector<Capture> & CaptureStore::list() {
    constexpr CaptureKind kinds[] = { CaptureKind::screenshot, CaptureKind::recording };
    std::string           key;
    for (const auto kind : kinds) {
        struct stat st{};  // It follows a link, because the user can put one there.
        const bool  there = ::stat(folder(kind).c_str(), &st) == 0;
        key += std::format("{}:{}:{};", folder(kind), there ? st.st_mtimespec.tv_sec : -1, st.st_mtimespec.tv_nsec);
    }
    if (key == list_key_) return list_;
    list_key_ = std::move(key);
    list_.clear();
    for (const auto kind : kinds) {
        const auto from = folder(kind);
        for (const FileInfo & f : list_folder(from))
            if (!f.folder && !f.link && belongs(kind, f.name))
                list_.push_back({ kind, from + "/" + f.name, f.name.substr(0, f.name.rfind('.')), file_size_label(f.size), f.size, f.modified_ms });
    }
    std::ranges::sort(list_, [](const Capture & a, const Capture & b) { return std::tie(b.modified_ms, b.title) < std::tie(a.modified_ms, a.title); });
    if (list_.size() > kMaxList) list_.resize(kMaxList);
    return list_;
}

Result<> CaptureStore::check_ours(std::string_view path) const {
    if (path.empty() || path.size() > 4096 || path.contains('\0')) return fail("the path is not valid");
    const bool slash = path.ends_with('/');
    if (slash) path.remove_suffix(1);
    const auto name = file_name(path), kind = extension(name);
    const auto info = file_info(std::string(path));
    if (name.empty() || name == "." || name == ".." || !info || info->link) return fail("the file does not exist");
    const bool annotation = info->folder && (kind == "cexannotation" || kind == "hexannotation" || kind == "scrawl");
    if (info->folder ? !annotation : slash) return fail("this is not a capture");

    const auto parent = real_path(folder_of(path));
    for (const auto & base : { root(), data_path() })
        for (const auto & name_of_folder : { kFolders[0], kFolders[1], kFolders[2], kTemporary })
            if (const auto ours = std::format("{}/{}", base, name_of_folder); base != "/" && real_folder(ours) && real_path(ours) == parent) return {};
    return fail("the file is not in a folder of the captures");
}

}  // namespace cex
