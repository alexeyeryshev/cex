#include "state.hpp"

#include "../net/private_file.hpp"
#include "receipt.hpp"

#include <algorithm>
#include <cstdlib>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace cex::router {
namespace {

constexpr size_t kMaxFile = 4 << 20;

// Old files have names such as "sendCaptures".
json::Value snake_keys(const json::Value & v) {
    if (const auto * list = v.array()) {
        json::Array out;
        for (const json::Value & item : *list) out.push_back(snake_keys(item));
        return { std::move(out) };
    }
    if (const auto * object = v.object()) {
        json::Object out;
        for (const auto & [key, item] : *object) {
            std::string name;
            for (const char c : key) c >= 'A' && c <= 'Z' ? (name += '_') += lower_ascii(c) : name += c;
            out.insert_or_assign(std::move(name), snake_keys(item));
        }
        return { std::move(out) };
    }
    return v;
}
template <class T> std::optional<T> load(const std::string & path) {
    const auto text = path.empty() ? Result<std::string>(fail("no path")) : read_private(path, kMaxFile);
    const auto json = text ? json::parse(*text) : std::nullopt;
    T          out;
    return json && from_json(snake_keys(*json), out) ? std::optional(std::move(out)) : std::nullopt;
}

bool safe_id(std::string_view id) { return !id.empty() && id.size() <= 128 && id != "." && !id.contains("..") && id.find_first_of(std::string_view("/\\:\0\t\r\n", 7)) == id.npos; }

bool secret_name(std::string_view word) {
    constexpr std::string_view kNames[] = { "authorization", "access_key", "private_key" }, kEnds[] = { "token", "secret", "password", "passwd", "api_key", "api-key", "apikey", "cookie" };
    const auto                 sign     = [](char c) { return !is_alnum(c) && c != '_' && c != '-'; };
    while (!word.empty() && sign(word.front())) word.remove_prefix(1);
    while (!word.empty() && sign(word.back())) word.remove_suffix(1);
    const std::string name = lower_ascii(word);
    return std::ranges::contains(kNames, name) || std::ranges::any_of(kEnds, [&](auto end) { return name.ends_with(end); });
}
bool secret(std::string_view word) {
    constexpr std::string_view kStarts[] = { "sk_", "rk_", "pk_", "gho_", "ghu_", "ghs_", "xoxp-", "xoxa-", "xoxr-", "xoxs-", "akia", "asia", "aiza", "whsec_" },
                               kParts[]  = { "sk-", "ghp_", "github_pat_", "xoxb-", "eyj" };
    return std::ranges::any_of(kStarts, [&](auto s) { return word.starts_with(s); }) || std::ranges::any_of(kParts, [&](auto p) { return word.contains(p); });
}

}  // namespace

std::string redact(std::string_view text) {
    constexpr std::string_view kBefore[] = { "bearer", "authorization", "token", "secret", "password", "passwd", "api_key", "apikey", "cookie" };
    constexpr std::string_view kKinds[]  = { "bearer", "bearer:", "basic", "basic:", "token" };
    std::vector<std::string>   out;
    bool                       hide = false;  // The next word is a secret.
    for (const std::string_view word : split_words(text)) {
        const std::string low  = lower_ascii(word);
        const size_t      mark = std::min(word.contains('=') ? word.find('=') : word.find(':'), word.size());
        if (hide) {
            hide = std::ranges::contains(kKinds, low);
            out.emplace_back(hide ? word : "[redacted]");
        } else if (mark < word.size() && secret_name(word.substr(0, mark))) {
            out.push_back(std::string(word.substr(0, mark + 1)) + "[redacted]");
            hide = mark + 1 == word.size();
        } else {
            hide = std::ranges::contains(kBefore, low);
            out.emplace_back(!hide && secret(low) ? "[redacted]" : word);
        }
    }
    return join(out, " ");
}

std::string State::path(std::string_view folder, std::string_view id) const {
    return folder_.empty() || !safe_id(id) ? "" : std::format("{}/{}/{}.{}", folder_, folder, id, folder == "deliveries" ? "hex-annotate-v1" : "json");
}
// Makes the folder and its parent, both private.
bool State::open(std::string_view folder) const {
    for (const std::string & dir : { folder_, std::format("{}/{}", folder_, folder) }) {
        const auto info = file_info(dir);
        if (dir.empty() || (info && info->link) || !make_folders(dir) || ::chmod(dir.c_str(), 0700) != 0) return false;
    }
    return true;
}
bool State::save(std::string_view folder, const Record & r) const {
    const std::string file = path(folder, r.capture_id);
    return !file.empty() && open(folder) && write_private(file, to_json(r)).has_value();
}

bool State::configured() const {
    const auto file = file_info(folder_ + "/config.json");
    return file && !file->link;
}
Config State::config() const { return load<Config>(folder_ + "/config.json").value_or(Config{}); }
bool   State::save(const Config & config) const { return open("") && write_private(folder_ + "/config.json", to_json(config)).has_value(); }

void State::log(const Record & about, std::string_view action, std::string_view detail, int64_t now) const {
    json::Writer w;
    w.open()("now_ms", now)("capture_id", redact(about.capture_id))("action", redact(action))("session", redact(about.session))("detail", cut(redact(detail), 200)).close();
    const Fd          file(open("") ? ::open((folder_ + "/log.jsonl").c_str(), O_WRONLY | O_APPEND | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0600) : -1);
    const std::string line = w.text() + "\n";
    if (file) (void) ::write(file.fd, line.data(), line.size());
}

std::vector<Record> State::retries() const {
    std::vector<Record> out;
    const std::string   folder = folder_ + "/retries";
    if (const auto info = file_info(folder); !info || info->link) return out;
    for (const FileInfo & f : list_folder(folder))
        if (auto r = extension(f.name) == "json" ? load<Record>(folder + "/" + f.name) : std::nullopt; r && safe_id(r->capture_id)) out.push_back(std::move(*r));
    std::ranges::stable_sort(out, {}, [](const Record & r) { return std::pair(r.sent_at_ms, std::string_view(r.capture_id)); });
    return out;
}
bool State::has_retry(std::string_view id) const { return file_info(path("retries", id)).has_value(); }
bool State::remove_retry(std::string_view id) const { return has_retry(id) && remove_file(path("retries", id)); }

Result<Record> State::take_undo(std::string_view id, int64_t now) const {
    const std::string file = path("undo", id);
    auto              r    = load<Record>(file);
    if (!r || !remove_file(file)) return fail("gone");
    if (now > r->undo_until_ms) return fail("too-old");
    return *std::move(r);
}

bool State::save_receipt(const Parcel & p, int64_t now) const {
    struct stat       st{};
    const std::string file = path("deliveries", p.id);
    if (file.empty() || ::stat(p.dir.c_str(), &st) != 0 || !open("deliveries")) return false;
    const Place place{ p.dir, static_cast<uint64_t>(st.st_dev), st.st_ino, p.id, static_cast<uint64_t>(p.created_ms) };
    uint64_t    generation = 0;
    ::arc4random_buf(&generation, sizeof generation);
    return write_private(file, to_json(issue_receipt(place, std::format("{:016x}", generation), static_cast<uint64_t>(now)))).has_value();
}

}  // namespace cex::router
