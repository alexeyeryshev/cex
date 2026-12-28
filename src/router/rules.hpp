// Which session of OpenCode gets an annotation. Pure functions: no file, no network, no clock.
//
//     const Decision d = decide(config, { .app = "Terminal", .cwd = "/work/app" }, sessions);
//     if (d.kind == Decision::deliver) send(d.session);
//     learn(config, context, "ses_1", "Fix the login", save_rule, home);   // The user made a choice.
//
// The first step that finds a session decides: an alias, a rule for the site, a rule for the folder of the terminal or a
// session in that folder, a rule for the app, the previous choice.
#pragma once
#include "../base/fields.hpp"

#include <span>

namespace cex::router {

enum class AutoSend : uint8_t { rules, confident, never };  // `confident` also sends to the previous choice.
enum class Delivery : uint8_t { steer, queue };             // Into the present work of the session, or after it.
enum class Reason : uint8_t { none, alias, site, terminal, app, last_pick };
enum class Scope : uint8_t { site, folder, app };  // What a rule is for.

// The session is an id, or the path of a folder: then the rule means the newest session in that folder.
struct Rule {
    std::string pattern, session, title, server;
    bool        operator==(const Rule &) const = default;
};
struct Config {
    bool              send_captures   = true;
    AutoSend          auto_send       = AutoSend::rules;
    Delivery          delivery        = Delivery::steer;
    int64_t           undo_window_sec = 12;
    bool              smart_routing   = true;
    std::vector<Rule> aliases, sites, terminals, apps, refused_rules;
    std::string       last_session, last_title, last_host, last_app;

    std::vector<Rule> & rules(Scope s) { return s == Scope::site ? sites : s == Scope::folder ? terminals : apps; }
};

// Where the user made the annotation.
struct Context {
    std::string app, bundle_id, window_title, url, cwd, alias;
    [[nodiscard]] bool empty() const { return app.empty() && bundle_id.empty() && url.empty() && cwd.empty(); }
};
struct Session {
    std::string id, title, directory;
    int64_t     updated_ms = 0;
    bool        busy       = false;
    [[nodiscard]] std::string_view name() const { return trim(title).empty() ? std::string_view(id) : trim(title); }
};

struct Decision {
    enum Kind : uint8_t { ask, deliver, disabled } kind = ask;
    std::string         session, title;  // For `ask`: the suggestion.
    Reason              reason = Reason::none;
    std::optional<Rule> rule;            // The saved rule that decided.
    [[nodiscard]] std::string via() const;
};
Decision decide(const Config & config, const Context & context, std::span<const Session> live);

// --- What the user can save as a rule ---------------------------------------------------------------------------------

struct ScopeOption {
    Scope       scope = Scope::app;
    std::string pattern, label, detail, bundle_id;
    bool        first_choice = false;
};
struct TargetOption {
    bool        folder = false;
    std::string target, label, detail;
};
std::vector<ScopeOption>   rule_scopes(const Context & context, std::span<const std::string> other_apps, std::string_view home);
std::optional<ScopeOption> default_scope(const Context & context, std::string_view home);
std::string                scope_label(const Context & context, std::string_view home);
std::vector<TargetOption>  rule_targets(const Session & session, std::string_view home);
// The positions of a saved rule in both lists. Adds an entry for a rule with a wider pattern, such as ".example.com".
std::pair<size_t, size_t> select_rule(std::vector<ScopeOption> & scopes, std::vector<TargetOption> & targets, const Decision & matched, std::string_view home);

bool save_rule(Config & config, Scope scope, std::string_view pattern, std::string_view target, std::string_view title);
bool remove_rule(Config & config, Scope scope, std::string_view pattern);
// Keeps the choice of the user for the next time, and saves a rule for the default scope if `save` is on.
void learn(Config & config, const Context & context, std::string_view session, std::string_view title, bool save, std::string_view home = {});
// The user does not want this session for this place.
void refuse(Config & config, const Context & context, std::string_view session);
bool refused(const Config & config, const Context & context, std::string_view session);

// --- Places -------------------------------------------------------------------------------------------------------------

// "example.com" for "https://www.Example.com:8443/a". Empty for damaged text.
std::string host_of(std::string_view url);
// One form for all spellings of a site: "host", "host:port", "host/path", or ".suffix". Empty for damaged text.
std::string site_key(std::string_view pattern);
// The folder that a terminal shows in the title of its window. Empty for another app, for "/", and for the home folder.
std::string terminal_folder(std::string_view app, std::string_view bundle_id, std::string_view title, std::string_view home);
std::string short_path(std::string_view path, std::string_view home);  // "~/work"

struct WindowInfo {
    std::string owner, title;
    int         width = 0, height = 0;
};
// The apps that the user sees, without the parts of the system and without Cex.
std::vector<std::string> visible_apps(std::span<const WindowInfo> windows, size_t max);

}  // namespace cex::router

namespace cex {
template <> inline constexpr auto kNames<router::AutoSend> = names<router::AutoSend>({
    { router::AutoSend::rules, "rules" }, { router::AutoSend::confident, "confident" }, { router::AutoSend::never, "never" } });
template <> inline constexpr auto kNames<router::Delivery> = names<router::Delivery>({ { router::Delivery::steer, "steer" }, { router::Delivery::queue, "queue" } });
template <> inline constexpr auto kNames<router::Reason>   = names<router::Reason>({
    { router::Reason::none, "none" }, { router::Reason::alias, "alias" }, { router::Reason::site, "site" }, { router::Reason::terminal, "terminal" },
    { router::Reason::app, "app" }, { router::Reason::last_pick, "last_pick" } });

template <> inline constexpr auto kFields<router::Rule> = std::tuple{ Field{ "pattern", &router::Rule::pattern }, Field{ "session", &router::Rule::session },
                                                                      Field{ "title", &router::Rule::title }, Field{ "server", &router::Rule::server } };
template <> inline constexpr auto kFields<router::Config> = std::tuple{
    Field{ "send_captures", &router::Config::send_captures },
    Field{ "auto_send", &router::Config::auto_send },
    Field{ "delivery", &router::Config::delivery },
    Field{ "undo_window_sec", &router::Config::undo_window_sec, +[](const int64_t & v) { return v >= 0; } },
    Field{ "smart_routing", &router::Config::smart_routing },
    Field{ "aliases", &router::Config::aliases },
    Field{ "sites", &router::Config::sites },
    Field{ "terminals", &router::Config::terminals },
    Field{ "apps", &router::Config::apps },
    Field{ "refused_rules", &router::Config::refused_rules },
    Field{ "last_session", &router::Config::last_session },
    Field{ "last_title", &router::Config::last_title },
    Field{ "last_host", &router::Config::last_host },
    Field{ "last_app", &router::Config::last_app },
};
}  // namespace cex
