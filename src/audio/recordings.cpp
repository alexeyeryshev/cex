#include "recordings.hpp"

#include "../base/text.hpp"

#include <algorithm>
#include <ranges>

namespace cex {
namespace {

// 0 for any other name.
int64_t id_of(std::string_view name) {
    if (!name.starts_with("rec-") || !name.ends_with(".wav")) return 0;
    const auto id = parse_number<int64_t>(name.substr(4, name.size() - 8));
    return id && *id > 0 && recording_name(*id) == name ? *id : 0;
}

struct Recording : FileInfo {
    int64_t id;
};
// Oldest first. A link is not a recording.
std::vector<Recording> recordings(const std::string & folder) {
    std::vector<Recording> out;
    for (auto & f : list_folder(folder))
        if (const auto id = id_of(f.name); id && !f.folder && !f.link) out.push_back({ std::move(f), id });
    std::ranges::sort(out, {}, &Recording::id);
    return out;
}

}  // namespace

std::string recording_name(int64_t id) { return std::format("rec-{}.wav", id); }

Result<uint64_t> save_recording(const std::string & folder, int64_t id, std::span<const float> samples, int rate) {
    if (id <= 0 || samples.empty()) return fail("the recording contains no audio");
    if (auto ok = make_folders(folder); !ok) return std::unexpected(ok.error());
    const std::string path = std::format("{}/{}", folder, recording_name(id));
    auto              file = WavWriter::create(path, rate);
    if (!file) return std::unexpected(file.error());
    if (auto ok = file->add(samples); !ok) return remove_file(path), std::unexpected(ok.error());  // The disk is full.
    return file->bytes();
}

std::vector<std::string> trim_recordings(const std::string & folder, uint64_t max_bytes) {
    std::vector<std::string> deleted;
    const auto               all   = recordings(folder);
    uint64_t                 total = 0;
    for (const auto & r : all) total += static_cast<uint64_t>(r.size);
    for (const auto & r : all) {
        if (total <= max_bytes) break;
        if (!remove_file(std::format("{}/{}", folder, r.name))) continue;
        total -= static_cast<uint64_t>(r.size);
        deleted.push_back(r.name);
    }
    return deleted;
}

}  // namespace cex
