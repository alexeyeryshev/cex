#include "modes/modes.hpp"
#include "list_page.hpp"

#include <sys/stat.h>

namespace cex {
using namespace ui;

namespace {

struct Page : ListPage {
    explicit Page(const Change & before = {}, const TestLook & look = {})
        : ListPage(Tab::modes, [](TestWindow & w) { return std::make_unique<ModesPane>(w.settings); }, before, look) {}
    [[nodiscard]] const Mode & mode(size_t i) const { return settings->dictation_modes.at(i); }
};
// The settings in the pictures of Hex 4.
void demo(Settings & s) {
    s.dictation_modes.push_back({ .id = "chat", .name = "Chat", .apps = { "Slack" }, .style = Style::casual, .cjk_spacing = false });
    s.personal_commands = { { "sig", "sign off", "Best, Alex" }, { "date", "my address", "", false } };
}

}  // namespace

TEST("pictures of the Modes page") {
    for (const bool dark : { true, false }) {
        const auto name = [&](std::string_view part) { return std::format("modes-{}{}", part, dark ? "" : "-light"); };
        for (const bool empty : { false, true }) {
            Page p(empty ? [](Settings & s) { s.dictation_modes.clear(); } : demo, { .dark = dark });
            p.picture(name(empty ? "empty" : "list"));
            p.click("Commands");
            p.stage.advance(1);
            p.picture(name(empty ? "commands-empty" : "commands"));
        }
    }
    Page(demo, { .size = { 660, 560 } }).picture("modes-narrow");
}

TEST("modes: apps and websites from a text") {
    struct Case {
        std::string_view text;
        Places           places;
    };
    for (const auto & [text, places] : std::initializer_list<Case>{
             { "Slack, slack, Notes, com.apple.Safari, org.mozilla.firefox, io.demo.client, app:app.local, My App, foo. bar, no-dot, HTTPS://WWW.Example.COM/path, docs.example.com, app.slack.com, dev.azure.com, DOCS.EXAMPLE.COM",
               { { "Slack", "Notes", "com.apple.Safari", "org.mozilla.firefox", "io.demo.client", "app.local", "My App", "foo. bar", "no-dot" }, { "example.com", "docs.example.com", "app.slack.com", "dev.azure.com" } } },
             { "app.slack.com, dev.azure.com, com.apple.Safari, host:mybox, app:my.tool.com", { { "com.apple.Safari", "my.tool.com" }, { "app.slack.com", "dev.azure.com", "mybox" } } },
             { "Safari,Firefox", { { "Safari", "Firefox" }, {} } },
             { "  , , ", {} },
         })
        CHECK(parse_places(text) == places);
}
TEST("modes: the summary") {
    const std::pair<Mode, std::string_view> cases[] = {
        { { .global = true, .apps = { "Slack" }, .language = "de" }, "Default for all apps" },
        { {}, "Unscoped" },
        { { .hosts = { ".example.org" } }, ".example.org" },
        { { .apps = { "Slack" }, .language = "ja-JP" }, "Slack · ja-JP" },
        { { .apps = { "Slack", "Notes" }, .hosts = { "docs.example.com" }, .language = "en-US", .replacements = { { "a", "b" }, { "c", "d" } } }, "Slack, Notes, docs.example.com · en-US · 2 rules" },
        { { .replacements = { { "a", "b" } } }, "Unscoped · 1 rules" },
    };
    for (const auto & [mode, summary] : cases) CHECK_EQ(summary_of(mode), summary);
}

TEST("modes: the controls of a card") {
    Page p(demo);
    CHECK_EQ(p.note(), "Give each app or site its own style and output rules.");
    CHECK(p.all("button", "Delete").size() == 1);  // Nobody can delete the global mode.
    p.click("Chat: Notes");
    p.click("Global: Casual");
    CHECK(p.mode(1).style == Style::notes && p.mode(0).style == Style::casual);
    p.click("Chat: CJK");
    p.click("Chat: Send");
    p.click("Chat: Clean");
    CHECK(p.mode(1).cjk_spacing && p.mode(1).send && !p.mode(1).clean && p.mode(0).clean);

    // Without cleanup, the switch has no effect.
    p.click("Global: Verbatim");
    p.click("Global: Clean");
    CHECK(p.note() == "Verbatim skips cleanup. Pick Polished, Casual, or Notes to use it." && p.mode(0).clean);
    p.click("Delete");
    CHECK(p.settings->dictation_modes.size() == 1 && p.mode(0).global);
}

TEST("modes: add a mode") {
    Page p;
    p.enter();
    CHECK_EQ(p.note(), "Enter a mode name.");
    p.add("Work", " , ");
    CHECK_EQ(p.note(), "Enter at least one app name, bundle ID, or host.");
    p.stage.type("Slack, github.com");  // The second field has the keyboard now.
    p.click("Add");
    CHECK(p.note() == "Added mode: Work" && p.fields() == "|");
    CHECK(p.mode(1).name == "Work" && p.mode(1).apps == std::vector<std::string>{ "Slack" } && p.mode(1).hosts == std::vector<std::string>{ "github.com" } && p.mode(1).style == Style::polished);
    p.add("Play", "Steam");
    CHECK(p.mode(2).id != p.mode(1).id);

    ::chmod(p.dir.path.c_str(), 0500);
    p.add("Third", "Notes");
    CHECK(p.note() == "Could not save dictation modes." && p.fields() == "Third|Notes" && p.settings->dictation_modes.size() == 3);
    ::chmod(p.dir.path.c_str(), 0700);
    (void) p.settings.update([](Settings & s) {
        while (s.dictation_modes.size() < 64) s.dictation_modes.push_back({ .id = std::format("m{}", s.dictation_modes.size()) });
    });
    p.enter();
    CHECK(p.note() == "Maximum number of modes reached." && p.settings->dictation_modes.size() == 64);
}

TEST("modes: commands") {
    Page p(demo);
    p.stage.type("text of the other tab");
    p.click("Commands");
    CHECK(p.fields() == "|" && p.note() == "Say a short phrase to insert text you use often.");
    const auto & all = p.settings->personal_commands;
    p.enter();
    CHECK_EQ(p.note(), "Enter a trigger phrase.");
    p.add("greet", " ");
    CHECK_EQ(p.note(), "Enter text to insert.");
    p.stage.type("Hello there");
    p.enter();
    CHECK(p.note() == "Added command: greet" && all.size() == 3 && all[2].trigger == "greet" && all[2].text == "Hello there" && all[2].enabled);
    p.add("SIGN OFF", "x");
    CHECK(p.note() == "A command with that trigger already exists." && all.size() == 3);
    p.escape();

    p.click("my address");
    p.click("sign off");
    CHECK(!all[0].enabled && all[1].enabled);
    p.click("Delete", 1);
    CHECK(all.size() == 2 && all[0].id == "sig" && all[1].trigger == "greet");

    (void) p.settings.update([](Settings & s) {
        while (s.personal_commands.size() < 256) s.personal_commands.push_back({ std::format("c{0}", s.personal_commands.size()), std::format("t{0}", s.personal_commands.size()), "x" });
    });
    p.add("one more", "x");
    CHECK(p.note() == "Maximum number of commands reached." && all.size() == 256);
    ::chmod(p.dir.path.c_str(), 0500);
    p.click("Delete", 0);
    CHECK(p.note() == "Could not save personal commands." && all.size() == 256);
    ::chmod(p.dir.path.c_str(), 0700);
}

TEST("modes: a long list") {
    Page p([](Settings & s) {
        for (int i = 0; i < 20; ++i) s.dictation_modes.push_back({ .id = std::format("m{}", i), .name = std::format("Mode {}", i), .apps = { "Slack" } });
    });
    // A card that is behind the bar gets no clicks.
    const Settings before = *p.settings;
    const Rect     bar = p.all("field")[0].rect.inset(-8), page = page_area({ size::window_w, size::window_h });
    p.stage.send({ .kind = Event::Kind::scroll, .at = { 500, 400 }, .scroll = { 0, -140 } });
    for (float y = bar.y; y < bar.bottom() + 24; y += 4)
        for (float x = page.x; x < page.right(); x += 12) p.stage.click({ x, y });
    CHECK(*p.settings == before);
    // The other tab starts at its top, and so does this one after the return.
    p.stage.press("Commands");
    p.stage.press("Modes");
    CHECK(p.stage.find("Global: CJK"));
}
TEST("modes: a narrow window") {
    Page       p(demo, { .size = { 660, 560 } });
    const auto rect = [&](std::string_view label) { return p.stage.find(label)->rect; };
    CHECK(rect("Chat: CJK").y > rect("Chat: Verbatim").bottom());  // The switches have a line of their own.
    p.click("Chat: Send");
    CHECK(p.mode(1).send);
}

}  // namespace cex
