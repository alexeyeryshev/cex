#include "fake_opencode.hpp"

#include "../../src/router/command.hpp"
#include "../../src/router/picker.hpp"
#include "../../src/router/receipt.hpp"
#include "../../src/ui/window.hpp"

#include <ranges>
#include <sys/stat.h>

namespace cex {
using namespace router;
namespace {

Rule rule(std::string pattern, std::string session, std::string title = {}) { return { std::move(pattern), std::move(session), std::move(title), {} }; }

// "deliver ses_1 rule:site Title", or "ask ses_1 site Title".
std::string answer(const Config & config, const Context & context, std::span<const Session> live) {
    const Decision d = decide(config, context, live);
    if (d.kind == Decision::disabled) return "disabled";
    return std::format("{} {} {} {}", d.kind == Decision::deliver ? "deliver" : "ask", d.session, d.kind == Decision::deliver ? d.via() : std::string(name_of(d.reason)), d.title);
}
constexpr std::string_view kNothing = "ask  none ";

Parcel parcel(const std::string & dir) { return { .dir = dir, .id = "cap-1", .summary = "Fix the header", .sheet_name = "", .sheet = "", .created_ms = 5, .duration_ms = 900 }; }

constexpr std::string_view kSessions =
    R"({"data":[{"id":"ses_1","title":"Docs","directory":"/work/docs","time":{"updated":10}},{"id":"ses_2","title":"","directory":"/work/web","time":{"updated":20,"busy":5}}]})";

// A router with its own folder and server.
struct Desk {
    TempFolder   temp;
    FakeOpenCode server;
    int64_t      now = 1'000'000;
    std::string  dir = temp / "a.hexannotation";
    Router       router{ { .folder = [this] { return temp / "annotation-router"; },
                           .read   = [](const std::string & d) -> Result<Parcel> { return parcel(d); },
                           .server = [this] { return server.endpoint(); },
                           .now    = [this] { return now; },
                           .home   = "/Users/example" } };
    Desk() { CHECK(make_folders(dir).has_value()), server.answers["GET /api/session"] = { 200, std::string(kSessions) }; }
};

}  // namespace

TEST("a host has one form") {
    const std::pair<std::string_view, std::string_view> cases[] = {
        { "https://www.Example.com:8443/a/b?q=1", "example.com" },
        { "http://user:pw@sub.example.com:80/x", "sub.example.com" },
        { "//www.github.com/org/repo", "github.com" },
        { "https://[::1]:3000/x", "[::1]" },
        { "plain.example.org/path", "plain.example.org" },
        { "example.com.", "example.com" },
        { "https://exa mple.com", "" },
        { "https://www.ex\tample.com", "" },
        { "https://", "" },
        { "  ", "" },
        { "http://a..b/", "" },
        { "http://a:70000/", "" },
        { "http://a:/", "" },
        { "http://[::1/", "" },
        { "http://a\\b/", "" },
        { "file:///etc/hosts", "" },
    };
    for (const auto & [url, host] : cases) CHECK_EQ(host_of(url), host);
    const std::pair<std::string_view, std::string_view> patterns[] = {
        { "http://localhost:4325/hex/", "localhost:4325/hex" },     { "http://localhost:80/hex/", "localhost/hex" },       { "https://www.example.com:443/docs", "example.com/docs" },
        { "https://example.com:8443/docs", "example.com:8443/docs" }, { "http://[::1]:8080/tasks/", "[::1]:8080/tasks" }, { ".Example.com", ".example.com" },
        { "github.com/Org/Repo#x", "github.com/org/repo" },
    };
    for (const auto & [pattern, key] : patterns) CHECK_EQ(site_key(pattern), key);
}

TEST("the first step of the ladder that finds a session decides") {
    const std::vector<Session> live{
        { "ses_site", "Site Live", "/tmp/r/site", 2 },   { "ses_exact", "Exact Live", "/tmp/r/exact", 3 },          { "ses_suffix", "Suffix Live", "/tmp/r/suffix", 4 },
        { "ses_short", "Short Dir", "/tmp/r/proj", 5 },  { "ses_long", "Long Dir", "/tmp/r/proj/app/web", 6 },      { "ses_app", "App Target", "/tmp/r/app", 7 },
        { "ses_last", "Last Target", "/tmp/r/last", 8 },
    };
    const Context api{ .url = "https://api.example.com/x" }, github{ .url = "https://www.github.com/org/repo" }, terminal{ .cwd = "/tmp/r/proj/app/web/pkg" };
    CHECK_EQ(answer({ .send_captures = false, .sites = { rule("api.example.com", "ses_exact") } }, api, live), "disabled");
    CHECK_EQ(answer({ .aliases = { rule("notes", "ses_alias", "Alias Rule") }, .sites = { rule("api.example.com", "ses_site") } }, { .url = api.url, .alias = "NOTES" }, live),
             "deliver ses_alias rule:alias Alias Rule");
    CHECK_EQ(answer({}, { .alias = "long d" }, live), "deliver ses_long rule:alias Long Dir");
    const Config sites{ .sites = { rule(".example.com", "ses_suffix", "Suffix"), rule("api.example.com", "ses_exact", "Exact") } };
    CHECK_EQ(answer(sites, api, live), "deliver ses_exact rule:site Exact");
    CHECK_EQ(answer(sites, { .url = "https://docs.example.com/a" }, live), "deliver ses_suffix rule:site Suffix");
    CHECK_EQ(answer({}, terminal, live), "deliver ses_long rule:terminal Long Dir");
    CHECK_EQ(answer({ .smart_routing = false }, terminal, live), kNothing);
    CHECK_EQ(answer({ .terminals = { rule("/tmp/r", "ses_app"), rule("/tmp/r/proj", "ses_short") } }, terminal, live), "deliver ses_short rule:terminal Short Dir");
    CHECK_EQ(answer({ .apps = { rule("term", "ses_app") } }, { .app = "Terminal", .bundle_id = "com.apple.Terminal" }, live), "deliver ses_app rule:app App Target");
    CHECK_EQ(answer({ .apps = { rule("term", "ses_gone") } }, { .app = "Terminal" }, live), kNothing);
    CHECK_EQ(answer({ .apps = { rule("term", "ses_gone") } }, { .app = "Terminal" }, {}), "deliver ses_gone rule:app ");
    Config last{ .auto_send = AutoSend::confident, .last_session = "ses_last", .last_title = "Last Target", .last_host = "github.com" };
    CHECK_EQ(answer(last, github, live), "deliver ses_last last-pick Last Target");
    last.auto_send = AutoSend::rules;
    CHECK_EQ(answer(last, github, live), "ask ses_last last_pick Last Target");
    CHECK_EQ(answer({ .sites = { rule("github.com", "ses_site") }, .refused_rules = { rule("github.com", "ses_site") } }, github, live), kNothing);
    CHECK_EQ(answer({ .auto_send = AutoSend::never, .sites = { rule("github.com", "ses_site", "Site Target") } }, github, live), "ask ses_site site Site Target");
}

TEST("a rule for a folder means the newest session in it") {
    const std::vector<Session> live{ { "ses_old", "Old", "/Users/dev/code/proj", 10 }, { "ses_new", "New", "/Users/dev/code/proj", 50 },
                                     { "ses_sub", "Sub", "/Users/dev/code/proj/sub", 99 }, { "ses_gh", "GH Root", "/Users/dev/gh", 5 } };
    const Config               config{ .sites = { rule("https://github.com", "ses_gh"), rule("https://github.com/org/proj", "/Users/dev/code/proj") } };
    CHECK_EQ(answer(config, { .url = "https://github.com/org/proj/issues/42" }, live), "deliver ses_new rule:site New");
    CHECK_EQ(answer(config, { .url = "https://github.com/org/other" }, live), "deliver ses_gh rule:site GH Root");
    CHECK_EQ(answer(config, { .url = "https://github.com/org/project" }, live), "deliver ses_gh rule:site GH Root");
}

TEST("a rule with a port is only for this port") {
    const std::vector<Session> live{ { "ses_a", "App A", "/code/a", 10 }, { "ses_b", "App B", "/code/b", 20 }, { "ses_c", "Any Port", "/code/c", 30 } };
    Config                     config;
    for (const auto & [pattern, session] : { std::pair("localhost:4325", "ses_a"), { "127.0.0.1:5295", "ses_b" }, { "[::1]:8080/tasks/", "ses_a" },
                                                  { "hex.localhost", "ses_c" }, { "example.com", "ses_c" }, { "example.com:8443", "ses_b" } })
        CHECK(save_rule(config, router::Scope::site, pattern, session, ""));
    const std::pair<std::string_view, std::string_view> cases[] = {
        { "http://localhost:4325/x", "ses_a" },    { "http://localhost:9999/x", "" },          { "http://localhost/", "" },
        { "http://127.0.0.1:5295/", "ses_b" },     { "http://127.0.0.1:5296/", "" },           { "http://[::1]:8080/tasks/4", "ses_a" },
        { "http://[::1]:9090/tasks/4", "" },       { "http://hex.localhost:1355/board", "ses_c" }, { "https://example.com:8443/", "ses_b" },
        { "https://example.com:7777/", "ses_c" },
    };
    for (const auto & [url, session] : cases) CHECK_EQ(decide(config, { .url = std::string(url) }, live).session, session);
    CHECK(save_rule(config, router::Scope::site, "[::1]:8080/tasks", "ses_b", "App B"));
    CHECK_EQ(config.sites.size(), 6u);
    CHECK(remove_rule(config, router::Scope::site, "http://localhost:4325/") && !remove_rule(config, router::Scope::site, "localhost:4325"));
}

TEST("a choice becomes a rule and ends an old refusal") {
    const Context page{ .app = "Terminal", .bundle_id = "com.apple.Terminal", .url = "https://www.Example.com/page", .cwd = "/tmp/r/x" };
    Config        c;
    refuse(c, page, "ses_site"), refuse(c, page, "ses_site");
    CHECK(c.refused_rules == std::vector{ rule("example.com", "ses_site") });
    CHECK(refused(c, page, "ses_site") && !refused(c, page, "ses_other"));
    learn(c, page, "ses_site", "Site Target", true);
    CHECK(c.last_session == "ses_site" && c.last_title == "Site Target" && c.last_host == "example.com" && c.last_app == "com.apple.Terminal");
    CHECK(c.sites == std::vector{ rule("example.com/page/", "ses_site", "Site Target") } && c.refused_rules.empty());
    CHECK(decide(c, { .url = "https://www.example.com/other" }, {}).kind == Decision::ask);

    Config folders;
    learn(folders, { .cwd = "/work/Proj" }, "ses_1", "A", true), learn(folders, { .cwd = "/work/proj/" }, "ses_2", "B", true);
    CHECK(folders.terminals == std::vector{ rule("/work/Proj", "ses_1", "A"), rule("/work/proj", "ses_2", "B") } && folders.last_host.empty());
    Config apps;
    refuse(apps, { .app = "Notes", .bundle_id = "com.apple.Notes" }, "ses_1");
    learn(apps, { .app = "Notes", .bundle_id = "com.apple.Notes" }, "ses_1", "A", true);
    CHECK(apps.apps == std::vector{ rule("com.apple.Notes", "ses_1", "A") } && apps.refused_rules.empty());
    // A wider refusal stays.
    Config wide{ .refused_rules = { rule(".example.com", "*"), rule("docs.example.com", "ses_1") } };
    learn(wide, { .url = "https://docs.example.com/a" }, "ses_1", "Docs", true);
    CHECK(wide.refused_rules == std::vector{ rule(".example.com", "*") });
    Config shell;
    refuse(shell, { .app = "Terminal", .cwd = "/work/repo" }, "ses_1");
    CHECK(shell.refused_rules[0].pattern == "/work/repo" && !refused(shell, { .app = "Terminal", .cwd = "/work/other" }, "ses_1"));
    // A choice for one site says nothing about another site.
    Config pick{ .auto_send = AutoSend::confident };
    learn(pick, { .app = "Browser", .url = "https://one.example.com" }, "ses_1", "Last", false);
    CHECK(pick.sites.empty() && decide(pick, { .app = "Browser", .url = "https://two.example.org" }, {}).session.empty());
}

TEST("a terminal shows its folder in the title") {
    const std::pair<std::string_view, std::string_view> cases[] = {
        { "~/code/proj — zsh — 120×40", "/Users/dev/code/proj" }, { "dev@host: ~/code/app/", "/Users/dev/code/app" }, { "zsh - /opt/work/svc", "/opt/work/svc" },
        { "proj (~/code/proj)", "/Users/dev/code/proj" },         { "file://localhost/opt/work/my%20svc", "/opt/work/my svc" }, { "[~/x]", "/Users/dev/x" },
        { "~", "" }, { "/Users/dev", "" }, { "/", "" }, { "~/code/../secret", "" }, { "vim", "" }, { "", "" }, { "()", "" }, { "/a%", "/a%" },
    };
    for (const auto & [title, folder] : cases) CHECK_EQ(terminal_folder("Terminal", "com.apple.Terminal", title, "/Users/dev"), folder);
    CHECK_EQ(terminal_folder("Safari", "com.apple.Safari", "~/code/proj", "/Users/dev"), "");
    CHECK_EQ(terminal_folder("", "com.mitchellh.ghostty", "~/code/proj", ""), "");
    CHECK_EQ(short_path("/Users/dev", "/Users/dev"), "~");
    CHECK_EQ(short_path("/Users/dev2/x", "/Users/dev"), "/Users/dev2/x");
}

TEST("the user can choose what a rule is for") {
    const std::string home   = "/Users/example";
    const auto        listed = [&](const Context & c, std::span<const std::string> others = {}) {
        std::string out;
        for (const ScopeOption & o : rule_scopes(c, others, home)) out += std::format("{} {} | {}{}\n", static_cast<int>(o.scope), o.pattern, o.label, o.first_choice ? " *" : "");
        return out;
    };
    const Context github{ .app = "Brave Browser", .bundle_id = "com.brave.Browser", .url = "https://www.github.com/acme/web-app/pull/42?tab=files" };
    CHECK_EQ(listed(github), "0 github.com/acme/web-app | github.com/acme/web-app *\n0 github.com | github.com\n2 com.brave.Browser | Brave Browser\n");
    const std::pair<std::string_view, std::string_view> sites[] = {
        { "https://figma.com/design/abc123/App", "figma.com/design/abc123 figma.com" }, { "https://linear.app/acme/issue/ENG-1", "linear.app/acme/ linear.app" },
        { "https://discord.com/channels/111/222", "discord.com/channels/111 discord.com" }, { "https://www.example.com/docs/intro#top", "example.com/docs/ example.com" },
        { "https://status.example.com:443/", "status.example.com" }, { "http://hex.localhost:4321/board/motion#top", "hex.localhost" },
        { "http://localhost:4325/hex/annotate/", "localhost:4325/hex/ localhost:4325" }, { "http://127.0.0.1:5295/", "127.0.0.1:5295" },
        { "http://[::1]:8080/tasks", "[::1]:8080/tasks/ [::1]:8080" }, { "http://localhost:80/", "localhost" }, { "chrome://settings", "" },
    };
    for (const auto & [url, want] : sites) CHECK_EQ(join(rule_scopes({ .url = std::string(url) }, {}, home) | std::views::transform(&ScopeOption::pattern), " "), want);
    CHECK_EQ(listed({ .app = "Ghostty", .bundle_id = "com.mitchellh.ghostty", .cwd = "/Users/example/code/web-app" }),
             "1 /Users/example/code/web-app | ~/code/web-app *\n2 com.mitchellh.ghostty | Ghostty\n");
    CHECK_EQ(listed({ .app = "Ghostty", .bundle_id = "com.mitchellh.ghostty", .cwd = "/Users/example" }), "2 com.mitchellh.ghostty | Ghostty *\n");
    CHECK_EQ(scope_label({ .cwd = "/Users/example/code/web-app" }, home), "web-app");

    const std::vector<WindowInfo> windows{ { "Brave Browser", "PR", 800, 600 }, { "Tiny", "X", 80, 600 }, { "Cex", "HUD", 800, 600 }, { "Window Server", "", 800, 600 },
                                           { "Finder", "Desktop", 1440, 900 }, { "Finder", "Docs", 800, 600 }, { "Terminal", "", 800, 600 }, { "terminal", "", 800, 600 },
                                           { "Notes", "", 800, 600 }, { "Preview", "", 800, 600 } };
    const auto                    apps = visible_apps(windows, 8);
    CHECK_EQ(join(apps, ","), "Brave Browser,Finder,Terminal,Notes,Preview");
    CHECK(listed(github, apps).ends_with("2 com.brave.Browser | Brave Browser\n2 Finder | Finder\n2 Terminal | Terminal\n2 Notes | Notes\n"));

    auto targets = rule_targets({ "ses_1", "Fix layout", "/Users/example/code/web-app" }, home);
    CHECK(targets.size() == 2 && targets[0].label == "Fix layout" && targets[0].detail == "This session, always" && targets[1].label == "web-app" &&
          targets[1].detail == "Newest session in ~/code/web-app");
    CHECK(rule_targets({ "ses_1", "", "/" }, home).size() == 1 && rule_targets({ "ses_1", "", "relative" }, home).size() == 1);

    // The rule that sent the annotation is in the lists, also if its pattern is wider.
    auto scopes = rule_scopes(github, {}, home);
    CHECK(select_rule(scopes, targets, { .reason = Reason::site, .rule = rule("github.com", "/Users/example/code/web-app/") }, home) == std::pair<size_t, size_t>(1, 1));
    CHECK(select_rule(scopes, targets, { .reason = Reason::site, .rule = rule(".example.com", "/Users/example/code") }, home) == std::pair<size_t, size_t>(0, 2));
    CHECK(scopes.size() == 4 && scopes[0].label == ".example.com" && scopes[0].detail == "Saved rule that matched" && targets[2].detail == "Newest session in ~/code");
}

TEST("the router reads the lists of all OpenCode versions") {
    const auto s = parse_sessions(R"({"cursor":{"next":null},"data":[
        {"id":"ses_loc","title":"Refactor","location":{"directory":"/v2","worktree":"/wt"},"directory":"/v1","cost":1.5e-5,"time":{"updated":1500,"busy":1400,"idle":1200,"archived":null}},
        {"id":"ses_nulls","title":null,"directory":null,"location":null,"parentID":null,"time":{"updated":1700,"busy":1700,"idle":null}},
        {"id":"ses_child","parentID":"ses_loc","time":{"updated":200}}, {"id":"ses_old","time":{"updated":1800,"archived":1900}}, {"id":7}, "text", 5,
        {"id":"ses_eq","title":"Equal","directory":"/eq","location":{"directory":""},"time":{"updated":1900,"busy":1500,"idle":1500,"archived":0}},
        {"id":"ses_absent","parentID":"","time":null}]})");
    CHECK_EQ(s.size(), 4u);
    CHECK(s[0].id == "ses_loc" && s[0].title == "Refactor" && s[0].directory == "/v2" && s[0].updated_ms == 1500 && s[0].busy);
    CHECK(s[1].id == "ses_nulls" && s[1].title.empty() && s[1].directory.empty() && s[1].busy);
    CHECK(s[2].id == "ses_eq" && s[2].directory == "/eq" && !s[2].busy && s[3].id == "ses_absent" && s[3].updated_ms == 0);
    CHECK_EQ(parse_sessions(R"([{"id":"ses_1"}])").size(), 1u);
    for (const std::string_view bad : { "", "not json", "[]", R"({"data":null})", R"({"other":[]})", "5" }) CHECK(parse_sessions(bad).empty());
    std::string many = "[";
    for (int i = 0; i < 520; ++i) many += std::format(R"({}{{"id":"ses_{}"}})", i ? "," : "", i);
    CHECK_EQ(parse_sessions(many + "]").size(), 500u);

    CHECK(parse_alive(R"({"ok":true})") && parse_alive(R"({"version":"1.2.3","pid":42})"));
    for (const std::string_view bad : { R"({"version":"1.2.3","pid":0})", R"({"ok":false})", R"({"ok":true} junk)", "{}", "[]" }) CHECK(!parse_alive(bad));
    CHECK_EQ(parse_message_id(R"({"data":{"id":"msg_abc123"}})"), "msg_abc123");
    CHECK_EQ(parse_message_id(R"({"id":"msg_top-9"})"), "msg_top-9");
    for (const std::string_view bad : { R"({"data":{"id":"ses_x"}})", R"({"data":{"id":"msg_bad/id"}})", "not json" }) CHECK_EQ(parse_message_id(bad), "");
}

TEST("the router finds the server only on this Mac") {
    const auto at = [](std::string_view json) {
        const auto e = parse_service(json);
        return e ? std::format("{} {} {}", e->host, e->port, e->authorization) : "none";
    };
    CHECK_EQ(at(R"({"url":"http://127.0.0.1:4096","password":"secret"})"), "127.0.0.1 4096 Basic b3BlbmNvZGU6c2VjcmV0");
    CHECK_EQ(at(R"({"url":"http://localhost:8123/","password":""})"), "localhost 8123 ");
    CHECK_EQ(at(R"({"url":"http://[::1]:65535/","password":null})"), "::1 65535 ");
    for (const std::string_view bad : { R"({"url":"https://127.0.0.1:4096"})", R"({"url":"http://example.com:4096"})", R"({"url":"http://127.0.0.1:0"})", R"({"url":"http://127.0.0.1:65536"})",
                                        R"({"url":"http://127.0.0.1"})", R"({"url":"http://127.0.0.1:4096/api"})", R"({"password":"x"})", "[]", "not json" })
        CHECK_EQ(at(bad), "none");

    const TempFolder dir;
    const auto       before = environment("XDG_STATE_HOME");
    ::setenv("XDG_STATE_HOME", dir.path.c_str(), 1);
    CHECK_EQ(find_endpoint().port, 4096);
    CHECK(make_folders(dir / "opencode").has_value());
    const auto write = [&](std::string_view name, int64_t pid, int port) {
        CHECK(write_file(dir / std::format("opencode/{}", name), std::format(R"({{"pid":{},"url":"http://127.0.0.1:{}"}})", pid, port)).has_value());
    };
    write("service.json", 0x7ffffff0, 1111);  // The process of this file does not exist.
    write("service-b.json", ::getpid(), 2222), write("service-c.json", ::getpid(), 3333), write("other.json", ::getpid(), 4444);
    CHECK_EQ(find_endpoint().port, 2222);
    CHECK(::unlink((dir / "opencode/service-b.json").c_str()) == 0 && ::symlink((dir / "opencode/other.json").c_str(), (dir / "opencode/service-b.json").c_str()) == 0);
    CHECK_EQ(find_endpoint().port, 3333);
    // A file without the number of its process counts.
    for (const std::string_view pid : { "", R"("pid":null,)", R"("pid":"7",)" }) {
        CHECK(write_file(dir / "opencode/service-c.json", std::format(R"({{{}"url":"http://127.0.0.1:5555"}})", pid)).has_value());
        CHECK_EQ(find_endpoint().port, 5555);
    }
    before.empty() ? ::unsetenv("XDG_STATE_HOME") : ::setenv("XDG_STATE_HOME", before.c_str(), 1);
}

TEST("the prompt has the summary and the contact sheet") {
    Parcel p{ .dir = "/tmp/my dir#1", .id = "x", .summary = "  say \"hi\"  ", .sheet_name = "", .sheet = "", .duration_ms = 900 };
    CHECK_EQ(prompt_body(p, Delivery::steer), R"({"text":"say \"hi\"\n\nNo images.\nRecorded at /tmp/my dir#1.\nThis capture is 900 ms long.","files":[],"delivery":"steer"})");
    p.sheet_name = "contact-sheet.png", p.sheet = "\x89PNG\r\n\x1a\nAB";
    p.summary = "[hex-annotate 0:01 · App · /x]\nOpen contact-sheet.png and frames/" + std::string(kLookAtImages) + "\n- #1 (0:01) click\nOpen it" + std::string(kLookAtImages);
    CHECK_EQ(prompt_body(p, Delivery::queue),
             R"({"text":"[hex-annotate 0:01 · App · /x]\nOpen frames/frame-NN.png only if a mark is illegible.\n- #1 (0:01) click\nOpen it)" + std::string(kLookAtImages) +
                 R"(\n\nAttached: contact-sheet.png (every keyframe in order). )"
                 R"(Keyframes are in frames/ in that folder if you need a closer look.\nRecorded at /tmp/my dir#1.\nThis capture is 900 ms long.",)"
                 R"("files":[{"uri":"data:image/png;base64,iVBORw0KGgpBQg==","name":"contact-sheet.png","mime":"image/png",)"
                 R"("description":"Hex contact sheet: the capture's keyframes in order"}],"delivery":"queue"})");
}

TEST("the files of the router are private and have no secrets") {
    const TempFolder dir;
    const State      state(dir / "router");
    const auto       record = [](std::string id, int64_t sent, int64_t until) { return Record{ std::move(id), "/b", "ses_1", "Site", "rule:site", sent, until, "sent" }; };
    CHECK(!state.configured() && state.config().undo_window_sec == 12 && state.retries().empty());
    Config c{ .send_captures = false, .auto_send = AutoSend::confident, .delivery = Delivery::queue, .undo_window_sec = 42, .smart_routing = false,
              .sites = { rule("github.com", "ses_b", "PR") }, .last_host = "github.com" };
    CHECK(state.save(c) && state.configured());
    CHECK_EQ(to_json(state.config()), to_json(c));
    CHECK_EQ(to_json(Config{}), R"({"send_captures":true,"auto_send":"rules","delivery":"steer","undo_window_sec":12,"smart_routing":true,)"
                                R"("aliases":[],"sites":[],"terminals":[],"apps":[],"refused_rules":[],"last_session":"","last_title":"","last_host":"","last_app":""})");
    CHECK(write_file(dir / "router/config.json", R"({"sendCaptures":false,"autoSend":"never","undoWindowSec":-4,"refusedRules":[{"pattern":"a","session":"b"}],"new":1})").has_value());
    CHECK(!state.config().send_captures && state.config().auto_send == AutoSend::never && state.config().undo_window_sec == 12 && state.config().refused_rules.size() == 1);

    CHECK(state.save_retry(record("cap-a", 200, 5000)) && state.save_retry(record("cap-b", 100, 6000)) && !state.save_retry(record("../evil", 1, 2)) && !state.save_retry(record("", 1, 2)));
    CHECK(state.retries().size() == 2 && state.retries()[0].capture_id == "cap-b");
    CHECK(state.remove_retry("cap-a") && !state.remove_retry("cap-a") && !state.remove_retry("../config"));
    CHECK(state.save_undo(record("cap-u", 1000, 9000)));
    CHECK(state.take_undo("cap-u", 8999).value().session == "ses_1");
    CHECK_EQ(state.take_undo("cap-u", 8999).error().message, "gone");
    CHECK(state.save_undo(record("cap-old", 1000, 4000)));
    CHECK_EQ(state.take_undo("cap-old", 4001).error().message, "too-old");
    CHECK_EQ(state.take_undo("../config", 0).error().message, "gone");

    state.log(record("cap-1", 0, 0), "sent", "hunter2 password=topsecret", 1000);
    CHECK_EQ(read_file(dir / "router/log.jsonl").value(), "{\"now_ms\":1000,\"capture_id\":\"cap-1\",\"action\":\"sent\",\"session\":\"ses_1\",\"detail\":\"hunter2 password=[redacted]\"}\n");
    struct stat st{};
    for (const auto & [name, mode] : { std::pair("router", 0700), { "router/retries", 0700 }, { "router/undo", 0700 }, { "router/retries/cap-b.json", 0600 },
                                       { "router/log.jsonl", 0600 }, { "router/config.json", 0600 } })
        CHECK(::stat((dir / name).c_str(), &st) == 0 && (st.st_mode & 0777) == mode);
    // A link in place of a folder is an error.
    CHECK(remove_tree(dir / "router/retries").has_value() && ::symlink("/tmp", (dir / "router/retries").c_str()) == 0);
    CHECK(!state.save_retry(record("cap-c", 1, 2)) && state.retries().empty());

    const std::pair<std::string_view, std::string_view> secrets[] = {
        { "Authorization: Bearer abc rest", "Authorization:[redacted] Bearer [redacted] rest" }, { "token abc", "token [redacted]" }, { "my_api_key=1", "my_api_key=[redacted]" },
        { "x sk-123 y", "x [redacted] y" }, { "GHP_abc", "[redacted]" }, { "http 500", "http 500" }, { "note: fine", "note: fine" },
        { "a=ghp_1", "[redacted]" }, { "\"password\":x", "\"password\":[redacted]" },
    };
    for (const auto & [text, want] : secrets) CHECK_EQ(redact(text), want);
}

TEST("a receipt fits only its own folder") {
    const Place   place{ "/a/b.hexannotation", 16'777'230, 99'887'766'554'433, "1700000000000-ab", 1'700'000'000'000 };
    const Receipt r = issue_receipt(place, "00ff00ff00ff00ff", 1'700'000'001'000);
    CHECK(verify_receipt(r, place) && verify_receipt(parse_receipt(to_json(r)).value(), place));
    for (Place other : { Place{ "/a/c", place.device, place.inode, place.id, place.created_ms }, Place{ place.dir, 1, place.inode, place.id, place.created_ms },
                         Place{ place.dir, place.device, 1, place.id, place.created_ms },
                         Place{ place.dir, place.device, place.inode, "x", place.created_ms }, Place{ place.dir, place.device, place.inode, place.id, 1 } })
        CHECK(!verify_receipt(r, other));
    CHECK_EQ(parse_receipt("x").error().message, "receipt is not valid JSON");
    CHECK_EQ(parse_receipt("{}").error().message, "receipt id is missing");
    CHECK_EQ(parse_receipt(R"({"id":"a","created_at_ms":1,"ready_at_ms":2,"generation":"g","sha256_hex":"zz"})").error().message, "receipt sha256_hex must be 64 hex characters");
}

TEST("a delivery goes to the session and can come back") {
    Desk d;
    d.server.answers["POST /api/session/ses_1/prompt"]        = { 200, R"({"data":{"id":"msg_1"}})" };
    d.server.answers["POST /api/session/ses_1/interrupt"]     = { 200, "{}" };
    d.server.answers["POST /api/session/ses_1/revert/stage"]  = { 200, "{}" };
    d.server.answers["POST /api/session/ses_1/revert/commit"] = { 200, "{}" };
    const auto sessions = wait_for(d.router.sessions());
    CHECK(sessions && sessions->size() == 2);
    int        changes = 0;
    const auto s       = d.router.changed.connect([&] { ++changes; });
    const Order order{ .dir = d.dir, .session = "ses_1", .title = "Docs", .via = "capsule", .context = { .app = "Notes", .bundle_id = "com.apple.Notes" }, .remember = true };
    Outcome     sent = wait_for(d.router.deliver(order));
    CHECK_EQ(sent.text, "delivered cap-1 -> ses_1 · remembered rule");
    CHECK(sent.ok && sent.message_id == "msg_1" && sent.record.undo_until_ms == d.now + 12'000 && changes == 1 && !d.router.delivering());
    CHECK_EQ(d.server.requests.back().body, prompt_body(parcel(real_path(d.dir)), Delivery::steer));
    CHECK_EQ(d.server.requests.back().authorization, "Basic eA==");
    CHECK(d.router.state().config().apps == std::vector{ rule("com.apple.Notes", "ses_1", "Docs") });
    const auto receipt = parse_receipt(read_file(d.temp / "annotation-router/deliveries/cap-1.hex-annotate-v1").value()).value();
    struct stat st{};
    CHECK(::stat(d.dir.c_str(), &st) == 0 && verify_receipt(receipt, { real_path(d.dir), static_cast<uint64_t>(st.st_dev), st.st_ino, "cap-1", 5 }));

    // The ring on the island can stop for some seconds, so a late click is fine.
    d.now += 12'000 + 25'000;
    d.server.requests.clear();
    const Undone back = wait_for(d.router.take_back(sent));
    CHECK(back.kind == Undone::taken_back && back.text == "Taken back");
    CHECK_EQ(join(d.server.lines(), "\n"), "POST /api/session/ses_1/interrupt?resume=false\nPOST /api/session/ses_1/revert/stage\nPOST /api/session/ses_1/revert/commit");
    CHECK_EQ(d.server.requests[1].body, R"({"messageID":"msg_1"})");
}

TEST("each end of an undo has its text") {
    const struct {
        int              interrupt, stage, commit;
        std::string_view message;
        Undone::Kind     kind;
        std::string_view text;
        size_t           requests;
    } cases[] = {
        { 404, 0, 0, "msg_1", Undone::taken_back, "Taken back", 1 },
        { 500, 0, 0, "msg_1", Undone::failed, "Couldn't undo (OpenCode unreachable)", 1 },
        { 200, 0, 0, "", Undone::kept, "Interrupted Docs (message kept)", 1 },
        { 200, 404, 0, "msg_1", Undone::taken_back, "Taken back", 2 },
        { 200, 409, 0, "msg_1", Undone::failed, "Couldn't revert — already started in Docs", 2 },
        { 200, 200, 404, "msg_1", Undone::taken_back, "Taken back", 3 },
        { 200, 200, 500, "msg_1", Undone::failed, "Couldn't revert — message kept in Docs", 4 },
    };
    Desk d;
    for (const auto & c : cases) {
        d.server.requests.clear();
        d.server.answers["POST /api/session/ses_1/interrupt"]     = { c.interrupt, "{}" };
        d.server.answers["POST /api/session/ses_1/revert/stage"]  = { c.stage, "{}" };
        d.server.answers["POST /api/session/ses_1/revert/commit"] = { c.commit, "{}" };
        d.server.answers["DELETE /api/session/ses_1/revert"]      = { 200, "{}" };
        const Outcome sent{ true, {}, { "cap-1", d.dir, "ses_1", "Docs", "capsule", d.now, d.now + 12'000, "sent" }, std::string(c.message) };
        CHECK(d.router.state().save_undo(sent.record));
        const Undone u = wait_for(d.router.take_back(sent));
        CHECK_EQ(u.text, c.text);
        CHECK(u.kind == c.kind && d.server.requests.size() == c.requests);
    }
    d.server.requests.clear();
    const Outcome old{ true, {}, { "cap-1", d.dir, "ses_1", "Docs", "capsule", 0, d.now - 30'001, "sent" }, "msg_1" };
    CHECK(d.router.state().save_undo(old.record));
    CHECK_EQ(wait_for(d.router.take_back(old)).text, "Too late to undo");
    CHECK(d.server.requests.empty());
}

TEST("a delivery that fails waits for a retry") {
    Desk        d;
    const Order order{ .dir = d.dir, .session = "ses_1", .title = "Docs", .via = "picker" };
    d.server.answers["POST /api/session/ses_1/prompt"] = { 500, "{}" };
    CHECK_EQ(wait_for(d.router.deliver(order)).text, "delivery failed (HTTP 500); queued for retry");
    d.server.answers["POST /api/session/ses_1/prompt"] = { 0, "" };  // No answer.
    CHECK_EQ(wait_for(d.router.deliver(order)).text, "OpenCode loopback unreachable; queued for retry");
    CHECK(d.router.state().retries().size() == 1 && d.router.state().retries()[0].status == "retry");
    CHECK_EQ(wait_for(d.router.retry_all()), "Retried 0/1 queued deliveries");
    d.server.answers["POST /api/session/ses_1/prompt"] = { 200, "{}" };
    CHECK_EQ(wait_for(d.router.retry_all()), "Retried 1/1 queued deliveries");
    CHECK(d.router.state().retries().empty());
    CHECK_EQ(wait_for(d.router.retry_all()), "No failed deliveries queued");
    CHECK_EQ(retry_note(0, 1, 1, 0), "Skipped 1/1 queued (already sending)");
    CHECK_EQ(retry_note(1, 2, 1, 0), "Retried 1/2 queued deliveries (1 skipped, already sending)");
    CHECK_EQ(retry_note(1, 2, 1, 1), "Delivered 1/2 (1 skipped, already sending, 1 retry file(s) stayed on disk)");
    CHECK_EQ(retry_note(1, 2, 0, 1), "Delivered 1/2 (1 retry file(s) stayed on disk)");

    for (const auto & [bad, text] : { std::pair(Order{ .dir = d.dir, .session = "a/b" }, "invalid session id"),
                                      { Order{ .dir = d.temp / "none", .session = "ses_1" }, "cannot resolve bundle directory" } })
        CHECK_EQ(wait_for(d.router.deliver(bad)).text, text);
    CHECK(::symlink(d.dir.c_str(), (d.temp / "link").c_str()) == 0);
    CHECK_EQ(wait_for(d.router.deliver({ .dir = d.temp / "link", .session = "ses_1" })).text, "bundle directory cannot be a symlink");
    CHECK_EQ(wait_for(send(d.router.state(), { .host = "example.com" }, parcel, order, 0)).text, "non-loopback host rejected");
}

TEST("the user can stop the automatic deliveries") {
    Desk desk;
    CHECK(desk.router.automatic());
    CHECK_EQ(desk.router.set_automatic(false), "Annotation auto-delivery paused");
    CHECK(!desk.router.automatic() && !desk.router.state().config().send_captures);
    CHECK(desk.router.change([](Config & c) { c.auto_send = AutoSend::never; }));
    CHECK_EQ(desk.router.set_automatic(true), "Annotation auto-delivery enabled");
    CHECK(desk.router.automatic() && desk.router.state().config().auto_send == AutoSend::rules);
    CHECK(remove_tree(desk.temp / "annotation-router").has_value() && ::symlink("/tmp", (desk.temp / "annotation-router").c_str()) == 0);
    CHECK_EQ(desk.router.set_automatic(false), "Could not save annotation router settings");
}

TEST("the card sends an annotation to the chosen session") {
    CHECK_EQ(join(rank_sessions({ { "ses_a", "", "", 10 }, { "ses_b", "", "", 20 }, { " ses_b ", "", "", 99 },
                                  { "  ", "", "", 100 }, { "ses_c", "", "", 20 } }, " ses_a ", 10) | std::views::transform(&Session::id), " "),
             "ses_a ses_b ses_c");
    Desk         d;
    RouterPicker picker(d.router);
    std::string  note;
    const auto   s = picker.note.connect([&](const std::string & text) { note = text; });
    ui::Stage    stage([&](ui::Ui & ui) {
        ui::Column page(ui, { 0, 0, 640, 600 });
        picker.draw(page);
    }, { 640, 400 }, ui::make_theme(true));
    // Waits for the text and then draws the card.
    const auto shows = [&](std::string_view text) {
        const bool good = run_until([&] { return note == text; });
        stage.send({});
        return good;
    };
    const Context notes{ .app = "Notes", .bundle_id = "com.apple.Notes" };
    picker.open(d.dir, notes);
    CHECK_EQ(note, "Checking OpenCode sessions…");
    CHECK(shows("") && stage.find("Refresh") && stage.find("Dismiss") && !stage.find("Skip"));
    CHECK(stage.press("Always send captures from Notes here"));
    d.server.answers["POST /api/session/ses_2/prompt"] = { 200, "{}" };
    CHECK(stage.press("Send"));  // The first row is the newest session. It has no title.
    CHECK_EQ(note, "Sending to ses_2…");
    CHECK(shows("delivered cap-1 -> ses_2 · remembered rule") && !picker.active());
    CHECK(d.router.state().config().apps == std::vector{ rule("com.apple.Notes", "ses_2", "ses_2") });

    picker.open(d.dir, notes);
    CHECK(shows("") && stage.press("Skip"));
    CHECK_EQ(note, "Won't suggest that session for Notes");
    CHECK(d.router.state().config().refused_rules == std::vector{ rule("com.apple.Notes", "ses_2") } && !stage.find("Skip"));
    d.server.answers["GET /api/session"] = { 200, "[]" };
    CHECK(stage.press("Refresh") && shows("No active OpenCode sessions found"));
    d.server.answers["GET /api/info"] = { 500, "" };
    CHECK(stage.press("Refresh") && shows("OpenCode server not reachable"));
    CHECK(stage.press("Dismiss") && !picker.active() && !stage.find("Refresh"));
}

TEST("the command line works without an app") {
    Desk        d;
    const auto  before = environment("XDG_STATE_HOME");
    ::setenv("XDG_STATE_HOME", d.temp.path.c_str(), 1);  // Never the real server.
    const auto port = std::format("--port={}", d.server.port);
    const auto run  = [&](std::string_view line) {
        std::vector<std::string_view> args = split_words(line);
        const std::string             p    = std::to_string(d.server.port);
        args.insert(args.end(), { "--port", p });
        const auto r = router_command(args, d.temp / "annotation-router", parcel);
        return std::format("{}{}{}", r.out, r.err, r.code);
    };
    const std::string bundle = d.dir;
    d.server.answers["POST /api/session/ses_1/prompt"] = { 200, "{}" };
    CHECK_EQ(run("status"), "configured=false send=true auto=rules delivery=steer opencode=true retries=0\n0");
    CHECK_EQ(run("sessions"), "ses_1\tDocs\t/work/docs\nses_2\t\t/work/web\n0");
    CHECK_EQ(run("decide Notes https://example.com/a /work/docs/x"), "deliver\tses_1\tterminal\trule:terminal\tDocs\n0");
    CHECK_EQ(run("decide Notes"), "ask\t\tnone\t\n0");
    CHECK_EQ(run("set auto Never"), "ok\n0");
    CHECK_EQ(run("set auto maybe"), "2");
    CHECK_EQ(run("set auto"), "error: expected <auto|delivery|send> <value>\n2");
    CHECK_EQ(run("set send off"), "ok\n0");
    CHECK_EQ(run("decide Notes https://www.example.com/a"), "disabled host=example.com\n0");
    CHECK_EQ(run("learn Notes ses_1 https://example.com/a --save-rule"), "learned (was_refused=false)\n0");
    CHECK_EQ(run("refuse Notes ses_1 https://example.com/a"), "refused\n0");
    CHECK_EQ(run("learn Notes ses_1 https://example.com/a"), "learned (was_refused=true)\n0");
    CHECK(run("config").contains(R"("sites":[{"pattern":"example.com/a/","session":"ses_1","title":"ses_1","server":""}])"));
    CHECK_EQ(run("send " + bundle + " ses_1"), "delivered cap-1 -> ses_1\n0");
    CHECK_EQ(run("send " + bundle + " ses_9"), "error: delivery failed (HTTP 404); queued for retry\n1");
    CHECK_EQ(run("retries"), std::format("cap-1\tses_9\t{}\n0", real_path(bundle)));
    CHECK_EQ(run("retry-all"), "error: delivery failed (HTTP 404); queued for retry\n1");
    CHECK_EQ(run("undo cap-1"), "undo-cleared (local only; remote message already posted) cap-1 (ses_1)\n0");
    CHECK_EQ(run("undo cap-1"), "error: gone\n1");
    CHECK_EQ(run("send x"), "error: expected <bundle_dir> <session_id> [title]\n2");
    CHECK_EQ(run("status --port 0"), "error: invalid --port (expected 1..=65535)\n2");
    const std::string typed = std::format("+{}", d.server.port);
    const auto        near  = router_command(std::vector<std::string_view>{ "status", "--host", " LocalHost ", "--port", typed }, d.temp / "annotation-router", parcel);
    CHECK(near.code == 0 && near.out.contains("opencode=true"));
    CHECK_EQ(run("status --what"), "error: unknown option '--what'\n2");
    CHECK(run("nothing").ends_with("undo|learn|refuse>\n2"));
    before.empty() ? ::unsetenv("XDG_STATE_HOME") : ::setenv("XDG_STATE_HOME", before.c_str(), 1);
}

}  // namespace cex
