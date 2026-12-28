#include "command.hpp"

#include "../base/files.hpp"
#include "../router/receipt.hpp"
#include "folder.hpp"
#include "keyframes.hpp"
#include "summary.hpp"

namespace cex {
namespace {
using namespace annotate;

// "1:02.5", "90", "1.5s", "250ms"
std::optional<int64_t> parse_clock(std::string_view text) {
    text                 = trim(text);
    const size_t colon   = text.find(':');
    int64_t      minutes = 0;
    if (colon != text.npos) {
        minutes = parse_number<int64_t>(text.substr(0, colon)).value_or(-1);
        text.remove_prefix(colon + 1);
    } else if (text.ends_with("ms")) {
        const auto ms = parse_number<int64_t>(trim(text.substr(0, text.size() - 2)));
        return ms && *ms >= 0 ? ms : std::nullopt;
    } else if (text.ends_with('s')) {
        text.remove_suffix(1);
    }
    const double seconds = parse_double(text).value_or(-1), ms = static_cast<double>(minutes) * 60'000 + std::round(seconds * 1000);
    return minutes >= 0 && seconds >= 0 && ms < 9e18 ? std::optional(static_cast<int64_t>(ms)) : std::nullopt;
}

struct Cli {
    std::string                   root;
    bool                          apply      = false;
    int64_t                       media_days = 14, folder_days = 30;
    std::vector<std::string_view> args   = {};
    CommandResult                 result = {};

    void        line(std::string_view text) { (result.out += text) += '\n'; }
    void        error(std::string_view text, int code) { result.err += std::format("error: {}\n", text), result.code = code; }
    std::string arg(size_t i, std::string_view fallback = {}) const { return std::string(i < args.size() ? args[i] : fallback); }

    void list() {
        for (const Found & f : find_annotations(root)) line(std::format("{}\t{}\t{}", f.id, duration_label(f.duration_ms), f.summary));
    }
    void show(std::string_view name) {
        if (args.empty()) return error("expected annotation id or path", 2);
        const auto        list    = find_annotations(root);
        const Found *     found   = pick(list, args[0]);
        std::string       dir     = found ? found->dir : arg(0);
        const auto        package = read_folder(dir);
        if (!package) return error(package.error().message, 1);
        const Annotation & a = package->annotation;
        while (dir.size() > 1 && dir.ends_with('/')) dir.pop_back();
        if (name == "summary") line(summary(a, dir));
        else if (name == "show") line(to_json(Package{ .annotation = a, .wrapped = false }));
        else line(std::format("ok {} strokes={} marks={} keyframes={} budget={}", a.id, a.strokes.size(), a.marks.size(), a.keyframes.size(), keyframe_budget(a.duration_ms)));
    }
    void set_destination() {
        if (args.size() < 2) return error("expected <manifest.json> <session> [title] [via]", 2);
        const auto info = file_info(arg(0));
        if (info && info->link) return error("manifest cannot be a symlink", 1);
        const auto text = read_file(arg(0), kMaxManifest);
        if (!text) return error("cannot read manifest", 1);
        if (!valid_utf8(*text)) return error("invalid utf-8", 1);
        auto package = parse_package(*text);
        if (!package) return error(package.error().message, 1);
        package->annotation.destination = { .session = arg(1), .title = arg(2, args[1]), .via = arg(3, "cli"), .sent_at_ms = now_ms() };
        const std::string json          = to_json(*package);
        if (!write_file(arg(0), json)) return error("cannot write manifest", 1);
        line(json);
    }
    void prune() {
        if (!args.empty()) return error(std::format("unexpected argument '{}'", args[0]), 2);
        const Expired old = expired(find_annotations(root), now_ms(), media_days, folder_days);
        line(std::format("prune_media={} expire_dirs={}", old.media.size(), old.folders.size()));
        if (!apply) return;
        for (const std::string & file : old.media)
            if (file_info(file).value_or(FileInfo{}).link || !remove_file(file)) error(std::format("failed to remove {}", file), 1);
        for (const std::string & dir : old.folders)
            if (!dir.ends_with(".hexannotation") || !remove_tree(dir)) error(std::format("failed to remove {}", dir), 1);
    }
    // The arguments of a receipt from `first`: the folder, the device, and the inode; then the id and the time.
    std::optional<router::Place> place(size_t first, size_t id) {
        const auto device = parse_number<uint64_t>(arg(first + 1)), inode = parse_number<uint64_t>(arg(first + 2)), created = parse_number<uint64_t>(arg(id + 1, "0"));
        if (!device || !inode || !created) return result.code = 2, std::nullopt;
        return router::Place{ arg(first), *device, *inode, arg(id), *created };
    }
    void receipt() {
        if (args.size() < 5) return error("expected <dir> <dev> <ino> <gen> <id> [created_ms]", 2);
        if (const auto p = place(0, 4)) line(to_json(router::issue_receipt(*p, args[3], static_cast<uint64_t>(now_ms()))));
    }
    void verify() {
        if (args.size() < 5) return error("expected <receipt.json> <dir> <dev> <ino> <id> [created_ms]", 2);
        const auto text = read_file(arg(0), 1 << 20);
        if (!text) return void(result.code = 1);
        const auto p = place(1, 4);
        if (!p) return;
        const auto r = router::parse_receipt(*text);
        if (!r) error(r.error().message, 1);
        else if (router::verify_receipt(*r, *p)) line("ok");
        else result.err = "mismatch\n", result.code = 1;
    }
    // The place in the video for a time of the capture.
    void seek() {
        if (args.empty()) return error("expected <clock> [offset_ms]", 2);
        const auto time = parse_clock(args[0]), offset = parse_number<int64_t>(arg(1, "0"));
        if (!time) return error("invalid clock", 2);
        if (!offset) return void(result.code = 2);
        const int64_t at = std::max<int64_t>(0, *time - *offset);
        line(std::format("{}\t{}", at, clock(at)));
    }

    void run(std::string_view name) {
        if (name == "list") list();
        else if (name == "show" || name == "summary" || name == "validate") show(name);
        else if (name == "set-dest") set_destination();
        else if (name == "prune") prune();
        else if (name == "receipt") receipt();
        else if (name == "verify-receipt") verify();
        else if (name == "seek") seek();
        else result = { 2, {}, "usage: cex annotate <list|show|summary|validate|set-dest|prune|receipt|verify-receipt|seek> [--dir PATH]\n" };
    }
};

}  // namespace

CommandResult annotate_command(CommandWords args, std::string root) {
    Cli cli{ std::move(root) };
    for (size_t i = 1; i < args.size(); ++i) {
        const std::string_view a = args[i], value = i + 1 < args.size() ? args[i + 1] : "";
        if (a == "--apply") cli.apply = true;
        else if (a == "--dir" && ++i < args.size()) cli.root = value;
        else if ((a == "--media-days" || a == "--bundle-days") && ++i < args.size()) {
            const auto days = parse_number<int64_t>(value);
            if (!days || *days < 0) return cli.error(std::format("invalid {}", a), 2), cli.result;
            (a == "--media-days" ? cli.media_days : cli.folder_days) = *days;
        } else if (a.starts_with("--")) return cli.error(std::format("unknown option '{}'", a), 2), cli.result;
        else cli.args.push_back(a);
    }
    cli.run(args.empty() ? "list" : args[0]);
    return std::move(cli.result);
}

}  // namespace cex
