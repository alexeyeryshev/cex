#include "release.hpp"

#include "../base/json.hpp"

#include <algorithm>
#include <ranges>

namespace cex::release {
namespace {

constexpr size_t   kMaxManifest = 256 << 10;
constexpr uint64_t kMaxInteger = (1ull << 53) - 1, kMaxArchive = 8ull << 30;

constexpr bool is_small(char c) { return (c >= 'a' && c <= 'z') || is_digit(c); }
constexpr bool is_printable(char c) { return c > ' ' && c < 0x7F; }

bool is_number(std::string_view s) { return (s.size() == 1 || !s.starts_with('0')) && parse_number<uint64_t>(s).value_or(UINT64_MAX) <= kMaxInteger; }
bool is_sha256(std::string_view s) {
    return s.size() == 64 && std::ranges::all_of(s, [](char c) { return is_digit(c) || (c >= 'a' && c <= 'f'); });
}
bool is_target(std::string_view s) {  // "macos-arm64" or "linux-x86_64"
    const auto parts = split(s, '-');
    return parts.size() <= 4 && std::ranges::all_of(parts, [&](std::string_view part) {
        return !part.empty() && std::ranges::all_of(part, [&](char c) { return is_small(c) || (c == '_' && part.data() != s.data()); });
    });
}
bool is_https(std::string_view s) { return s.starts_with("https://") && s.size() > 8 && !std::string_view("/?#").contains(s[8]) && std::ranges::all_of(s, is_printable); }
bool is_word(std::string_view s) { return !s.empty() && std::ranges::all_of(s, is_printable); }
bool is_line(std::string_view s) {
    for (size_t i = 0; i < s.size();)
        if (const char32_t c = next_char(s, i); c < ' ' || (c >= 0x7F && c < 0xA0)) return false;
    return !s.empty();
}
bool is_bundle_id(std::string_view s) {
    return s.size() <= 255 && std::ranges::all_of(split(s, '.'), [](std::string_view part) {
        return !part.empty() && std::ranges::all_of(part, [](char c) { return is_alnum(c) || c == '-'; });
    });
}
bool is_bundle_name(std::string_view s) {
    return s.size() > 4 && s.size() <= 255 && s.ends_with(".app") && !s.starts_with('.') && !s.contains("..") && s.find_first_of("/\\:") == s.npos && is_line(s);
}
// The path of an archive contains its checksum: PREFIX/SHA256/NAME.
bool is_file_below(std::string_view url, std::string_view prefix) {
    if (!url.starts_with(prefix)) return false;
    const auto name = url.substr(prefix.size());
    return !name.empty() && name.size() <= 200 && is_alnum(name[0]) && std::ranges::all_of(name, [](char c) { return is_alnum(c) || std::string_view("._+-").contains(c); });
}

struct Manifest {
    struct Distribution {
        std::optional<std::string> version, command;
    };
    std::string                                       app, artifact, channel, version;
    std::optional<std::string>                        notes_url;
    bool                                              required = false;
    uint64_t                                          rollout  = 0;
    std::map<std::string, Archive, std::less<>>      targets;
    std::map<std::string, Distribution, std::less<>> distributions;
};

// Reads the fields of a manifest. One damaged field makes the whole manifest invalid, also if the decision does not need it.
struct Fields {
    using Valid = bool (*)(std::string_view);
    bool valid = true;

    void require(bool condition) { valid = valid && condition; }
    std::string text(const json::Value & from, std::string_view key, size_t max, Valid check = nullptr) {
        const json::Value * v = from.find(key);
        const std::string * s = v ? v->string() : nullptr;
        size_t              units = 0;  // The server counts the units of UTF-16.
        if (s)
            for (size_t i = 0; i < s->size();) units += next_char(*s, i) > 0xFFFF ? 2 : 1;
        require(s && units <= max && (!check || check(*s)));
        return valid ? *s : std::string();
    }
    std::optional<std::string> optional_text(const json::Value & from, std::string_view key, size_t max, Valid check) {
        return from.find(key) ? std::optional(text(from, key, max, check)) : std::nullopt;
    }
    uint64_t number(const json::Value & from, std::string_view key, uint64_t min, uint64_t max) {
        const json::Value * v = from.find(key);
        const double        n = v && v->number() ? *v->number() : -1;
        require(n >= static_cast<double>(min) && n <= static_cast<double>(max) && n == std::floor(n));
        return valid ? static_cast<uint64_t>(n) : 0;
    }
};

std::optional<Manifest> parse_manifest(std::string_view text, const Server & server) {
    const auto          root    = text.size() <= kMaxManifest && valid_utf8(text) ? json::parse_strict(text) : std::nullopt;
    const json::Value * release = root ? root->find("release") : nullptr;
    const json::Value * targets = release ? release->find("targets") : nullptr;
    const json::Value * distributions = release ? release->find("distributions") : nullptr;
    if (!targets || !targets->object() || targets->object()->size() > 64 || !distributions || !distributions->array() || distributions->array()->size() > 32) return {};

    Fields   f;
    Manifest m;
    f.number(*root, "schema", 1, 1);
    f.number(*root, "sequence", 1, kMaxInteger);
    f.text(*root, "published_at", 2048);
    m.app       = f.text(*root, "app", 32, is_name);
    m.artifact  = f.text(*root, "artifact", 32, is_name);
    m.channel   = f.text(*root, "channel", 32, is_name);
    m.version   = f.text(*release, "version", 128, is_version);
    m.notes_url = f.optional_text(*release, "notes_url", 2048, is_https);
    m.rollout   = f.number(*release, "rollout_percent", 0, 100);
    if (const json::Value * required = release->find("required")) {
        f.require(required->boolean());
        m.required = release->flag("required");
    }
    for (const auto & [name, file] : *targets->object()) {
        Archive a{ .url = f.text(file, "url", 2048), .size = f.number(file, "size", 0, kMaxArchive), .sha256 = f.text(file, "sha256", 64, is_sha256) };
        f.require(is_target(name) && is_file_below(a.url, std::format("{}/{}/files/{}/", server.path, m.app, a.sha256)));
        a.url.insert(0, server.origin);
        m.targets.emplace(name, std::move(a));
    }
    for (const json::Value & item : *distributions->array()) {
        const std::string      kind = f.text(item, "kind", 32, is_name);
        Manifest::Distribution d;
        if (kind != "direct") {
            d.version = f.optional_text(item, "version", 128, is_version);
            d.command = f.optional_text(item, "command", 512, is_line);
            for (const char * key : { "package", "formula", "cask", "id", "bucket", "attribute", "repository" }) f.optional_text(item, key, 256, is_word);
        }
        f.require(m.distributions.emplace(kind, std::move(d)).second);
    }
    return f.valid ? std::optional(std::move(m)) : std::nullopt;
}

}  // namespace

bool is_name(std::string_view s) {
    return !s.empty() && s.size() <= 32 && is_small(s[0]) && !is_digit(s[0]) && std::ranges::all_of(s, [](char c) { return is_small(c) || c == '-'; });
}

bool is_version(std::string_view s) {
    const size_t dash    = s.find('-');
    const auto   numbers = split(s.substr(0, dash), '.');
    if (s.size() > 128 || numbers.size() != 3 || !std::ranges::all_of(numbers, is_number)) return false;
    return dash == s.npos || std::ranges::all_of(split(s.substr(dash + 1), '.'), [](std::string_view part) {
        const bool digits = std::ranges::all_of(part, is_digit);
        return !part.empty() && (digits ? is_number(part) : std::ranges::all_of(part, [](char c) { return is_alnum(c) || c == '-'; }));
    });
}

Checked<std::string> notarized(std::string_view bundle_id, std::string_view team) {
    if (!is_bundle_id(bundle_id)) return std::unexpected(Fault::bundle_id);
    if (team.size() != 10 || !std::ranges::all_of(team, [](char c) { return is_digit(c) || (c >= 'A' && c <= 'Z'); })) return std::unexpected(Fault::malformed);
    // The two numbers are the marks of Apple for a Developer ID certificate.
    return std::format("anchor apple generic and identifier \"{}\" and certificate 1[field.1.2.840.113635.100.6.2.6] exists and certificate "
                       "leaf[field.1.2.840.113635.100.6.1.13] exists and certificate leaf[subject.OU] = \"{}\" and notarized", bundle_id, team);
}

Checked<Server> check(const Feed & feed) {
    const std::unexpected bad(Fault::malformed);
    if (!is_name(feed.app) || !is_name(feed.artifact) || !is_name(feed.channel) || !is_line(feed.requirement) || feed.requirement.size() > 2048) return bad;
    if (!is_target(feed.target)) return std::unexpected(Fault::wrong_target);
    if (!is_bundle_id(feed.bundle_id)) return std::unexpected(Fault::bundle_id);
    if (!is_bundle_name(feed.bundle)) return std::unexpected(Fault::path);
    if (feed.max_archive > kMaxArchive) return std::unexpected(Fault::size);

    const bool https = starts_ascii(feed.url, "https://");
    if (feed.url.size() > 1024 || (!https && !(feed.loopback && starts_ascii(feed.url, "http://")))) return bad;
    const std::string_view rest      = std::string_view(feed.url).substr(https ? 8 : 7);
    const std::string      authority = lower_ascii(rest.substr(0, rest.find('/')));
    std::string_view       path      = rest.substr(authority.size());

    const bool   six   = authority.starts_with('[');  // An IPv6 address: "[::1]:8443"
    const size_t colon = authority.find(':', six ? std::min(authority.find(']'), authority.size()) : 0);
    std::string  host  = authority.substr(0, colon);
    if (colon != authority.npos && parse_number<uint16_t>(std::string_view(authority).substr(colon + 1)).value_or(0) == 0) return bad;
    if (!https && host != "localhost" && host != "127.0.0.1" && host != "[::1]") return bad;
    const std::string_view name = six && host.ends_with(']') ? std::string_view(host).substr(1, host.size() - 2) : host;
    if (name.empty() || !std::ranges::all_of(name, [&](char c) { return is_small(c) || c == '.' || c == (six ? ':' : '-'); })) return bad;

    if (path.ends_with('/')) path.remove_suffix(1);
    for (const std::string_view part : split(path, '/') | std::views::drop(1))
        if (part.empty() || part == "." || part == ".." || part.size() > 128 || !std::ranges::all_of(part, [](char c) { return is_alnum(c) || std::string_view("._-").contains(c); })) return bad;
    return Server{ (https ? "https://" : "http://") + authority, std::string(path) };
}

Checked<std::string> manifest_url(const Feed & feed) {
    return check(feed).transform([&](const Server & s) { return std::format("{}{}/{}/{}/{}.json", s.origin, s.path, feed.app, feed.artifact, feed.channel); });
}

Decision decide(const Feed & feed, std::string_view manifest, const Install & me) {
    const auto reject = [](std::string_view why) { return Decision{ .action = Decision::reject, .reason = why }; };
    const auto none   = [](std::string_view why) { return Decision{ .action = Decision::none, .reason = why }; };
    const auto server = check(feed);
    const auto m      = server && !me.version.empty() && me.bucket >= 0 && me.bucket < 100 ? parse_manifest(manifest, *server) : std::nullopt;
    if (!m) return reject("malformed");
    if (m->app != feed.app) return reject("wrong_app");
    if (m->artifact != feed.artifact) return reject("wrong_artifact");
    if (m->channel != feed.channel) return reject("wrong_channel");

    Decision d{ .action = Decision::notify, .version = m->version };
    if (me.distribution == "direct") {
        const auto file = m->targets.find(feed.target);
        if (file == m->targets.end()) return none("no_target");
        d.action  = Decision::install;
        d.archive = file->second;
    } else {
        d.distribution = me.distribution;
        d.notes_url    = m->notes_url;
        if (me.distribution != "unknown") {
            const auto listed = m->distributions.find(me.distribution);
            if (listed == m->distributions.end()) return none("distribution_unlisted");
            if (!listed->second.version) return none("distribution_pending");
            d.version = *listed->second.version;
            d.command = listed->second.command;
        }
    }
    // The checksum names a build better than the version does.
    if (d.action == Decision::install && me.sha256 ? d.archive.sha256 == *me.sha256 : d.version == me.version) return none("up_to_date");
    if (me.channel && *me.channel != feed.channel) d.reason = "switch";
    else if (m->required) d.reason = "required";
    else if (std::cmp_less(me.bucket, m->rollout)) d.reason = "update";
    else return none("rollout_deferred");
    return d;
}

std::optional<std::strong_ordering> compare_versions(std::string_view a, std::string_view b) {
    struct Parts {
        std::array<uint64_t, 3>       numbers{};
        std::vector<std::string_view> tags;  // "rc", "2"
    };
    const auto parse = [](std::string_view s) -> std::optional<Parts> {
        s = trim(s);
        if (s.starts_with('v') || s.starts_with('V')) s.remove_prefix(1);
        if (s.ends_with('+')) return {};
        s = s.substr(0, s.find('+'));
        if (s.empty() || s.ends_with('-')) return {};
        const size_t dash    = s.find('-');
        const auto   numbers = split(s.substr(0, dash), '.');
        Parts        out;
        if (numbers.size() > 3) return {};
        for (const auto & [text, to] : std::views::zip(numbers, out.numbers)) {
            const auto n = parse_number<uint64_t>(text);
            if (!n) return {};
            to = *n;
        }
        if (dash != s.npos) out.tags = split(s.substr(dash + 1), '.');
        return out;
    };
    const auto x = parse(a), y = parse(b);
    if (!x || !y) return {};
    if (const auto order = x->numbers <=> y->numbers; order != 0) return order;
    if (x->tags.empty() || y->tags.empty()) return x->tags.empty() <=> y->tags.empty();  // 1.0.0 comes after 1.0.0-rc.
    return std::lexicographical_compare_three_way(x->tags.begin(), x->tags.end(), y->tags.begin(), y->tags.end(), [](std::string_view s, std::string_view t) {
        const auto m = parse_number<uint64_t>(s), n = parse_number<uint64_t>(t);
        if (m && n) return *m <=> *n;
        return m || n ? n.has_value() <=> m.has_value() : s <=> t;  // A number comes before a word.
    });
}

}  // namespace cex::release
