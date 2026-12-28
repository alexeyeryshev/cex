#include "rules.hpp"

#include "../base/files.hpp"

#include <algorithm>
#include <ranges>

namespace cex::router {
namespace {

constexpr size_t kMaxScopes = 6, kMaxOtherApps = 3, kMaxTargets = 4;

bool same(std::string_view a, std::string_view b) { return lower(trim(a)) == lower(trim(b)); }
bool contains(std::string_view text, std::string_view part) { return !trim(part).empty() && lower(text).contains(lower(trim(part))); }
bool begins(std::string_view text, std::string_view part) { return !trim(part).empty() && lower(text).starts_with(lower(trim(part))); }
bool control(char c) { return static_cast<unsigned char>(c) < ' ' || c == 0x7f; }

std::string_view trim_folder(std::string_view path) {
    path = trim(path);
    while (path.size() > 1 && path.ends_with('/')) path.remove_suffix(1);
    return path;
}
bool inside(std::string_view path, std::string_view folder) {
    path = trim_folder(path), folder = trim_folder(folder);
    return !path.empty() && !folder.empty() && path.starts_with(folder) && (path.size() == folder.size() || folder == "/" || path[folder.size()] == '/');
}
bool project_folder(std::string_view path) { return trim_folder(path).size() > 1 && path.starts_with('/'); }

// --- Sites --------------------------------------------------------------------------------------------------------------

struct Site {
    std::string        scheme, host, path;  // The host is lowercase, without "www." and without dots at the end.
    std::optional<int> port;                // Empty for the usual port of the scheme.
    [[nodiscard]] std::string        address() const { return port ? std::format("{}:{}", host, *port) : host; }
    [[nodiscard]] std::optional<int> real_port() const { return port ? port : scheme == "https" ? std::optional(443) : scheme == "http" ? std::optional(80) : std::nullopt; }
    [[nodiscard]] std::string        path_key() const {
        std::string key = lower(path);
        key.resize(key.find_last_not_of('/') + 1);
        return key;
    }
};

bool valid_host(std::string_view host) {
    if (host.starts_with('[')) return host.size() >= 4 && host.ends_with(']');
    return !host.empty() && host.size() <= 253 && !host.starts_with('.') && !host.contains("..") &&
           std::ranges::all_of(host, [](char c) { return is_alnum(c) || c == '.' || c == '-' || c == '_' || c & 0x80; });
}
std::optional<Site> parse_site(std::string_view s) {
    Site site;
    s = trim(s);
    if (const size_t at = s.find("://"); at != s.npos) {
        site.scheme = lower_ascii(s.substr(0, at));
        if (at == 0 || !is_alpha(s[0]) || !std::ranges::all_of(site.scheme, [](char c) { return is_alnum(c) || c == '+' || c == '-' || c == '.'; })) return {};
        s.remove_prefix(at + 3);
    } else if (s.starts_with("//")) s.remove_prefix(2);

    const size_t     end  = std::min(s.find_first_of("/?#"), s.size());
    std::string_view host = s.substr(0, end);
    if (std::ranges::any_of(host, [](char c) { return control(c) || c == ' ' || c == '\\'; })) return {};
    if (s.substr(end).starts_with('/')) site.path = std::string(std::from_range, s.substr(end) | std::views::take_while([](char c) { return !control(c) && c != ' ' && c != '?' && c != '#'; }));
    host.remove_prefix(host.rfind('@') + 1);

    // An address such as "[::1]:3000" has colons in the host.
    const size_t name = host.starts_with('[') ? host.find(']') + 1 : std::min(host.find(':'), host.size());
    if (name < host.size()) {
        const auto port = host[name] == ':' ? parse_number<uint16_t>(host.substr(name + 1)) : std::nullopt;
        if (!port) return {};
        if (!(site.scheme == "http" && *port == 80) && !(site.scheme == "https" && *port == 443)) site.port = *port;
    }
    site.host = lower(host.substr(0, name));
    if (!site.host.starts_with('[')) {
        site.host.resize(site.host.find_last_not_of('.') + 1);
        if (site.host.starts_with("www.")) site.host.erase(0, 4);
    }
    return valid_host(site.host) ? std::optional(std::move(site)) : std::nullopt;
}

// Two patterns with the same key are the same rule.
std::string rule_key(Scope scope, std::string_view pattern) {
    return scope == Scope::app ? lower(trim(pattern)) : scope == Scope::folder ? std::string(trim_folder(pattern)) : site_key(pattern);
}

// On these sites, the first or the first two parts of the path name a project.
int project_depth(std::string_view host, std::string_view first) {
    constexpr std::string_view kTwo[]    = { "github.com", "gitlab.com", "bitbucket.org", "codeberg.org", "sr.ht" };
    constexpr std::string_view kOne[]    = { "linear.app", "notion.so", "notion.site", "figma.com", "docs.google.com", "drive.google.com", "app.slack.com",
                                             "discord.com", "vercel.com", "dash.cloudflare.com", "x.com", "twitter.com", "reddit.com" };
    constexpr std::string_view kNested[] = { "design", "file", "board", "document", "d", "channels" };
    return std::ranges::contains(kTwo, host) || (std::ranges::contains(kOne, host) && std::ranges::contains(kNested, lower(first))) ? 2 : 1;
}
// "github.com/org/repo", or "example.com/page/": the last "/" shows that the rule holds for all pages under it.
std::string sub_site(const Site & site) {
    auto parts = split(site.path, '/');
    std::erase(parts, "");
    if (parts.empty()) return {};
    if (project_depth(site.host, parts[0]) == 2 && parts.size() > 1) return std::format("{}/{}/{}", site.address(), parts[0], parts[1]);
    return std::format("{}/{}/", site.address(), parts[0]);
}

bool system_window(std::string_view owner, std::string_view title) {
    constexpr std::string_view kNames[] = { "cex", "cex dev", "hex", "blood hex", "blood-hex", "window server", "windowserver", "dock", "control center", "controlcentre", "systemuiserver",
                                            "notification center", "notificationcenter", "spotlight", "wallpaper", "windowmanager", "loginwindow", "universalcontrol" };
    const std::string name = lower(trim(owner));
    return name.empty() || std::ranges::contains(kNames, name) || (name == "finder" && (trim(title).empty() || same(title, "desktop")));
}

// --- The ladder ----------------------------------------------------------------------------------------------------------

struct Ladder {
    const Config &           config;
    const Context &          context;
    std::span<const Session> live;

    using Found = std::optional<Decision>;
    static Found found(const Session & s, Reason reason) { return Decision{ .session = s.id, .title = s.title, .reason = reason, .rule = {} }; }

    // The session of a rule. Nothing if the user refused it, or if it does not exist now.
    [[nodiscard]] Found follow(const Rule & rule, Reason reason) const {
        const std::string_view id = trim(rule.session);
        const Session *        s  = nullptr;
        if (id.starts_with('/')) {
            for (const Session & candidate : live) {
                if (!project_folder(id) || !inside(candidate.directory, id) || refused(config, context, candidate.id)) continue;
                // A session in exactly this folder is better than one in a folder below it.
                const auto rank = [&](const Session & x) { return std::pair(trim_folder(x.directory) == trim_folder(id), x.updated_ms); };
                if (!s || rank(candidate) > rank(*s)) s = &candidate;
            }
            return s ? Found(Decision{ .session = s->id, .title = s->title, .reason = reason, .rule = rule }) : Found{};
        }
        const auto at = std::ranges::find(live, id, &Session::id);
        if (at != live.end()) s = &*at;
        if (id.empty() || refused(config, context, id) || (!s && !live.empty() && reason != Reason::alias)) return {};
        return Decision{ .session = std::string(id), .title = rule.title.empty() && s ? s->title : rule.title, .reason = reason, .rule = rule };
    }
    // The rule with the highest rank that has a session. `rank` gives 0 for a rule that does not fit.
    template <class Rank> Found best(const std::vector<Rule> & rules, Reason reason, Rank rank) const {
        Found  out;
        size_t top = 0;
        for (const Rule & rule : rules) {
            const size_t r = rank(rule.pattern);
            if (r <= top) continue;
            if (auto d = follow(rule, reason)) out = std::move(d), top = r;
        }
        return out;
    }

    [[nodiscard]] Found alias() const {
        if (trim(context.alias).empty()) return {};
        if (auto d = best(config.aliases, Reason::alias, [&](const std::string & p) { return same(p, context.alias) ? 1 : 0; })) return d;
        for (const Session & s : live)
            if ((begins(s.title, context.alias) || begins(s.id, context.alias)) && !refused(config, context, s.id)) return found(s, Reason::alias);
        return {};
    }
    // The longest path is the best, then a host with a port, then a host, then the longest suffix.
    [[nodiscard]] Found site() const {
        const auto url = parse_site(context.url);
        if (!url) return {};
        const std::string path = url->path_key();
        return best(config.sites, Reason::site, [&](const std::string & pattern) -> size_t {
            const std::string key = site_key(pattern);
            if (key.starts_with('.')) return key.size() > 1 && url->host.ends_with(key) ? key.size() : 0;
            const auto want = parse_site(key);
            if (!want || want->host != url->host || (want->port && want->port != url->real_port())) return 0;
            const std::string under = want->path_key();
            if (under.empty()) return want->port ? 1'001 : 1'000;
            return path.starts_with(under) && (path.size() == under.size() || path[under.size()] == '/') ? 2'000 + 2 * under.size() + (want->port ? 1 : 0) : 0;
        });
    }
    [[nodiscard]] Found terminal() const {
        const auto depth = [&](std::string_view folder) { return inside(context.cwd, folder) ? trim(folder).size() : 0; };
        if (auto d = best(config.terminals, Reason::terminal, depth)) return d;
        const Session * s = nullptr;
        if (config.smart_routing)
            for (const Session & x : live)
                if (depth(x.directory) > (s ? depth(s->directory) : 0) && !refused(config, context, x.id)) s = &x;
        return s ? found(*s, Reason::terminal) : Found{};
    }
    [[nodiscard]] Found app() const {
        return best(config.apps, Reason::app, [&](const std::string & p) { return contains(context.bundle_id, p) || contains(context.app, p) ? 1 : 0; });
    }
    [[nodiscard]] Found last_pick() const {
        const bool here = !config.last_host.empty() ? same(host_of(context.url), config.last_host) : contains(context.bundle_id, config.last_app) || contains(context.app, config.last_app);
        if (!config.smart_routing || !here) return {};
        auto d = follow({ .pattern = {}, .session = config.last_session, .title = config.last_title, .server = {} }, Reason::last_pick);
        if (d) d->rule.reset();
        return d;
    }
};

// --- The title of a terminal ---------------------------------------------------------------------------------------------

bool terminal_app(std::string_view app, std::string_view bundle_id) {
    constexpr std::string_view kBundles[] = { "com.apple.terminal", "dev.warp.warp-stable", "co.zeit.hyper", "com.panic.prompt" };
    constexpr std::string_view kParts[]   = { "ghostty", "iterm", "wezterm", "alacritty", "kitty" };
    constexpr std::string_view kApps[]    = { "terminal", "iterm", "iterm2", "ghostty", "kitty", "alacritty", "wezterm", "warp", "hyper", "tabby" };
    const std::string          bundle     = lower(trim(bundle_id));
    return std::ranges::contains(kBundles, bundle) || std::ranges::any_of(kParts, [&](auto p) { return bundle.contains(p); }) || std::ranges::contains(kApps, lower(trim(app)));
}
std::string percent_decode(std::string_view s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        unsigned byte = 0;
        if (s[i] == '%' && i + 2 < s.size() && std::from_chars(s.data() + i + 1, s.data() + i + 3, byte, 16).ptr == s.data() + i + 3) out += static_cast<char>(byte), i += 2;
        else out += s[i];
    }
    return valid_utf8(out) ? out : std::string();
}
// A folder in one part of the title, or nothing.
std::string folder_in(std::string_view text, std::string_view home) {
    text = trim(text);
    if ((text.starts_with('(') && text.ends_with(')')) || (text.starts_with('[') && text.ends_with(']'))) text = trim(text.substr(1, std::max<size_t>(text.size(), 2) - 2));
    std::string path(text);
    if (text.starts_with("file://")) {
        const size_t slash = text.find('/', 7);
        path               = slash == text.npos ? "" : percent_decode(text.substr(slash));
    }
    if (path.size() > 512 || path.contains("://") || (path + "/").contains("/../") || std::ranges::any_of(path, control)) return {};
    if (path.starts_with("~/") && !home.empty()) path = std::format("{}{}", trim_folder(home), path.substr(1));
    path = trim_folder(path);
    return project_folder(path) && path != trim_folder(home) ? path : "";
}

}  // namespace

std::string Decision::via() const { return reason == Reason::last_pick ? "last-pick" : std::format("rule:{}", name_of(reason)); }

Decision decide(const Config & config, const Context & context, std::span<const Session> live) {
    if (!config.send_captures) return { .kind = Decision::disabled, .session = {}, .title = {}, .rule = {} };
    const Ladder ladder{ config, context, live };
    for (const auto step : { &Ladder::alias, &Ladder::site, &Ladder::terminal, &Ladder::app, &Ladder::last_pick }) {
        auto d = (ladder.*step)();
        if (!d) continue;
        if (d->reason == Reason::last_pick ? config.auto_send == AutoSend::confident : config.auto_send != AutoSend::never) d->kind = Decision::deliver;
        return *std::move(d);
    }
    return {};
}

bool refused(const Config & config, const Context & context, std::string_view session) {
    const std::string host = host_of(context.url);
    return std::ranges::any_of(config.refused_rules, [&](const Rule & rule) {
        const std::string p = lower(trim(rule.pattern));
        if (p.empty() || (rule.session != "*" && rule.session != session)) return false;
        return p == "*" || host == p || (p.starts_with('.') && host.ends_with(p)) || contains(context.app, p) || contains(context.bundle_id, p) || inside(lower(context.cwd), p);
    });
}

std::vector<ScopeOption> rule_scopes(const Context & context, std::span<const std::string> other_apps, std::string_view home) {
    std::vector<ScopeOption> out;
    const auto               add = [&](Scope scope, std::string pattern, std::string label, std::string_view detail) -> bool {
        const auto known = [&](const ScopeOption & o) {
            return o.scope == Scope::app && (same(o.label, label) || same(o.pattern, pattern) || (!o.bundle_id.empty() && same(o.bundle_id, pattern)));
        };
        if (out.size() >= kMaxScopes || pattern.empty() || (scope == Scope::app && std::ranges::any_of(out, known))) return false;
        out.push_back({ scope, std::move(pattern), std::move(label), std::string(detail), {}, out.empty() });
        return true;
    };
    const auto site = parse_site(context.url);
    if (site && (site->scheme.empty() || site->scheme == "http" || site->scheme == "https")) {
        if (site->host.size() > 10 && site->host.ends_with(".localhost")) add(Scope::site, site->host, site->host, "This site, on any port");
        else {
            if (const std::string sub = sub_site(*site); !sub.empty()) add(Scope::site, sub, sub, "This page and pages under it");
            add(Scope::site, site->address(), site->address(), "The whole site");
        }
    } else if (project_folder(trim(context.cwd)) && trim_folder(context.cwd) != trim_folder(home)) {
        add(Scope::folder, std::string(trim_folder(context.cwd)), short_path(context.cwd, home), "Terminal folder, and folders in it");
    }
    const std::string app(trim(context.app)), bundle(trim(context.bundle_id));
    if (add(Scope::app, bundle.empty() ? app : bundle, app.empty() ? bundle : app, "Any window of this app")) out.back().bundle_id = bundle;
    size_t others = 0;
    for (const std::string & other : other_apps)
        if (others < kMaxOtherApps && !system_window(other, "window") && add(Scope::app, std::string(trim(other)), std::string(trim(other)), "Other visible app · any window")) ++others;
    return out;
}
std::optional<ScopeOption> default_scope(const Context & context, std::string_view home) {
    auto scopes = rule_scopes(context, {}, home);
    return scopes.empty() ? std::nullopt : std::optional(std::move(scopes[0]));
}
std::string scope_label(const Context & context, std::string_view home) {
    const auto scope = default_scope(context, home);
    return !scope ? "" : scope->scope == Scope::folder ? file_name(scope->pattern) : scope->label;
}

std::vector<TargetOption> rule_targets(const Session & session, std::string_view home) {
    std::vector<TargetOption> out;
    const std::string         id(trim(session.id)), folder(trim_folder(session.directory));
    if (!id.empty()) out.push_back({ false, id, std::string(session.name()), "This session, always" });
    if (project_folder(folder)) out.push_back({ true, folder, file_name(folder), "Newest session in " + short_path(folder, home) });
    return out;
}

std::pair<size_t, size_t> select_rule(std::vector<ScopeOption> & scopes, std::vector<TargetOption> & targets, const Decision & matched, std::string_view home) {
    const Rule        rule    = matched.rule.value_or(Rule{});
    const Scope       scope   = matched.reason == Reason::site ? Scope::site : matched.reason == Reason::terminal ? Scope::folder : Scope::app;
    const std::string pattern(trim(rule.pattern)), target(trim(rule.session)), key = rule_key(scope, pattern);

    auto at = std::ranges::find_if(scopes, [&](const ScopeOption & o) {
        return o.scope == scope && (rule_key(scope, o.pattern) == key || (scope == Scope::app && (same(o.bundle_id, pattern) || same(o.label, pattern))));
    });
    if (at == scopes.end()) {
        at = scopes.insert(scopes.begin(), { scope, pattern, scope == Scope::folder ? short_path(pattern, home) : pattern, "Saved rule that matched", {}, false });
        if (scopes.size() > kMaxScopes) scopes.pop_back();
    }
    const bool folder = target.starts_with('/');
    auto       to     = std::ranges::find_if(targets, [&](const TargetOption & o) { return o.folder == folder && (folder ? trim_folder(o.target) == trim_folder(target) : o.target == target); });
    if (to == targets.end() && project_folder(target) && targets.size() < kMaxTargets)
        to = targets.insert(to, { true, std::string(trim_folder(target)), file_name(trim_folder(target)), "Newest session in " + short_path(target, home) });
    return { at - scopes.begin(), to == targets.end() ? 0 : to - targets.begin() };
}

bool save_rule(Config & config, Scope scope, std::string_view pattern, std::string_view target, std::string_view title) {
    const std::string key = rule_key(scope, pattern), session(trim(target)), text(scope == Scope::folder ? trim_folder(pattern) : trim(pattern));
    if (key.empty() || session.empty()) return false;
    auto & rules = config.rules(scope);
    auto   at    = std::ranges::find(rules, key, [&](const Rule & r) { return rule_key(scope, r.pattern); });
    if (at == rules.end()) at = rules.insert(at, Rule{});
    at->pattern = text, at->session = session, at->title = trim(title);
    // The user wants this session here now, so an old refusal of exactly this pair ends.
    std::erase_if(config.refused_rules, [&](const Rule & r) {
        return same(r.session, session) && (rule_key(scope, r.pattern) == key || (scope == Scope::site && same(r.pattern, host_of(text))));
    });
    return true;
}
bool remove_rule(Config & config, Scope scope, std::string_view pattern) {
    const std::string key = rule_key(scope, pattern);
    return !key.empty() && std::erase_if(config.rules(scope), [&](const Rule & r) { return rule_key(scope, r.pattern) == key; }) > 0;
}

void learn(Config & config, const Context & context, std::string_view session, std::string_view title, bool save, std::string_view home) {
    config.last_session = session;
    config.last_title   = title;
    config.last_host    = host_of(context.url);
    config.last_app     = trim(trim(context.bundle_id).empty() ? context.app : context.bundle_id);
    if (const auto scope = default_scope(context, home); save && scope) save_rule(config, scope->scope, scope->pattern, session, title);
}
void refuse(Config & config, const Context & context, std::string_view session) {
    const std::string host = host_of(context.url);
    const std::string pattern(!host.empty() ? host : !trim(context.cwd).empty() ? trim(context.cwd) : !trim(context.bundle_id).empty() ? trim(context.bundle_id) : trim(context.app));
    const bool        known = std::ranges::any_of(config.refused_rules, [&](const Rule & r) { return same(r.pattern, pattern) && (r.session == "*" || r.session == session); });
    if (!pattern.empty() && !known) config.refused_rules.push_back({ pattern, std::string(session), {}, {} });
}

std::string host_of(std::string_view url) { return parse_site(url).value_or(Site{}).host; }
std::string site_key(std::string_view pattern) {
    if (trim(pattern).starts_with('.')) return lower(trim(pattern));
    const auto site = parse_site(pattern);
    return site ? site->address() + site->path_key() : "";
}

std::string terminal_folder(std::string_view app, std::string_view bundle_id, std::string_view title, std::string_view home) {
    if (!terminal_app(app, bundle_id)) return {};
    std::string text(cut(trim(title), 512));
    for (const std::string_view separator : { " — ", " – ", " - ", " | " }) text = replace_all(text, separator, "\n");
    for (const std::string_view part : split(text, '\n')) {  // "name: ~/work", "~/work (fish)", "fish (~/work)"
        const size_t colon = part.rfind(':'), open = part.rfind('(');
        for (const std::string_view piece : { part, part.substr(colon == part.npos ? part.size() : colon + 1), part.ends_with(')') && open != part.npos ? part.substr(open) : "" })
            if (std::string folder = folder_in(piece, home); !folder.empty()) return folder;
    }
    return {};
}

std::string short_path(std::string_view path, std::string_view home) {
    path = trim_folder(path), home = trim_folder(home);
    if (home.size() < 2 || !inside(path, home)) return std::string(path);
    return "~" + std::string(path.substr(home.size()));
}

std::vector<std::string> visible_apps(std::span<const WindowInfo> windows, size_t max) {
    std::vector<std::string> out;
    for (const WindowInfo & w : windows)
        if (out.size() < max && w.width >= 120 && w.height >= 80 && !system_window(w.owner, w.title) && std::ranges::none_of(out, [&](const auto & app) { return same(app, w.owner); }))
            out.emplace_back(trim(w.owner));
    return out;
}

}  // namespace cex::router
