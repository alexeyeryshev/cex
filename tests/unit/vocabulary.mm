#include "vocabulary/vocabulary.hpp"
#include "list_page.hpp"
#include "text/vocabulary.hpp"

#include <sys/stat.h>

namespace cex {
using namespace ui;

namespace {

struct Page : ListPage {
    explicit Page(const Change & before = {}, const VocabularyServices & services = {}, const TestLook & look = {})
        : ListPage(Tab::vocabulary, [=](TestWindow & w) { return std::make_unique<VocabularyPane>(w.settings, services); }, before, look) {}
    [[nodiscard]] std::string rules() const { return join(split(print_rules(settings->replacements), '\n'), "; "); }
    [[nodiscard]] std::string terms() const { return print_csv(settings->vocabulary); }
};
auto rules(std::string_view text) {
    return [=](Settings & s) { s.replacements = parse_replacements(text); };
}
// The settings in the pictures of Hex 4.
void demo(Settings & s) {
    s.replacements = parse_replacements("open code=>OpenCode; blood hex=>Blood Hex; para keet=>Parakeet; hex dsp=>hex_dsp");
    s.snippets     = parse_snippets("my email=>name@example.com; greet=>Hello, and welcome");
    s.vocabulary   = { { "Blood Hex", { "blood hacks", "bloodex" } }, { "OpenCode", {} } };
}
VocabularyServices with_import() {
    return { .import_hex = []() -> Task<std::string> { co_return "Imported 12 transcripts, 2 modes from Hex (1 skipped)."; } };
}

}  // namespace

TEST("pictures of the Vocabulary page") {
    for (const bool dark : { true, false }) {
        const TestLook look{ .dark = dark };
        const auto     name = [&](std::string_view part) { return std::format("vocabulary-{}{}", part, dark ? "" : "-light"); };
        Page           p(demo, with_import(), look);
        p.picture(name("list"));
        p.click("Blood Hex");
        p.picture(name("edit"));
        p.click("Cancel");
        p.write("café au lait", "Café au lait ☕");
        p.stage.key(key::tab);
        p.picture(name("field"));
        for (const auto tab : { "Terms", "Snippets" }) {
            p.click(tab);
            p.stage.advance(1);
            p.picture(name(lower(tab)));
        }
        Page({}, with_import(), look).picture(name("empty"));
    }
    Page(demo, with_import(), { .size = { 660, 560 } }).picture("vocabulary-narrow");
}

TEST("vocabulary: add and delete with the keyboard and the pointer") {
    Page p;
    CHECK_EQ(p.note(), "Set how a name or phrase should be spelled.");
    p.enter();
    CHECK(p.note() == "Enter the phrase you say." && p.settings->replacements.empty());
    p.add("ok", " K ");
    CHECK(p.rules() == "ok=>K" && p.fields() == "|");
    CHECK_EQ(p.note(), "Click either side of a replacement to edit it.");
    p.stage.type("hex dsp");
    CHECK_EQ(p.note(), "Leave the second field empty to remove the phrase.");
    p.click("Add");
    CHECK(p.rules() == "ok=>K; hex dsp=>" && p.all("row", "Remove phrase").size() == 1);
    p.click("Delete", 0);
    CHECK_EQ(p.rules(), "hex dsp=>");

    p.write("draft", "text");
    p.stage.key(key::tab, mod::shift);
    p.stage.type("other");  // Tab selects the other field, in both directions.
    CHECK_EQ(p.fields(), "other|text");
    p.escape();
    CHECK(p.fields() == "|" && !p.closed);
    p.escape();
    CHECK(p.closed);
}

TEST("vocabulary: wrong entries stay in the bar with a note") {
    struct Case {
        std::string_view tab, left, right, note;
    };
    constexpr std::string_view used = "That phrase is already in use. Edit the existing row or use another phrase.", sign = "The phrase can’t contain => or start with ~.";
    for (const auto & [tab, left, right, note] : std::initializer_list<Case>{
             { "Replacements", "  ", "x", "Enter the phrase you say." }, { "Replacements", "a=>b", "x", sign }, { "Replacements", "~git", "x", sign }, { "Replacements", " OPEN code", "x", used },
             { "Snippets", "", "x", "Enter the phrase you say." },       { "Snippets", "a=>b", "x", sign },     { "Snippets", "hello", " ", "Enter the text to insert." },
             { "Snippets", "My Email!", "x", used },                     { "Snippets", " ?! ", "x", "Enter a spoken phrase." },
             { "Terms", " ", "x", "Enter a term to add." },
         }) {
        Page           p(demo);
        const Settings before = *p.settings;
        p.stage.press(tab);
        p.add(left, right);
        CHECK_EQ(p.note(), note);
        CHECK(*p.settings == before && p.fields() == std::format("{}|{}", left, right));
        p.stage.type("y");  // A change removes the note.
        CHECK(p.note() != note);
    }
}

TEST("vocabulary: a click on a side of a row edits this side") {
    Page p(rules("open code=>OpenCode; ~git=>Git; web kit=>WebKit"));
    p.stage.type("another draft");
    p.click("Git");
    CHECK(p.fields() == "git|Git" && p.note() == "Return saves your changes. Escape cancels.");
    p.stage.type("X");
    p.stage.key(key::tab);
    p.stage.type("hub");
    CHECK_EQ(p.fields(), "hub|X");
    p.enter();
    CHECK_EQ(p.rules(), "open code=>OpenCode; ~hub=>X; web kit=>WebKit");
    CHECK_EQ(p.fields(), "another draft|");

    p.click("web kit");
    p.stage.type("a");
    p.click("Save", 1);  // The first one is in the bar.
    CHECK_EQ(p.rules(), "open code=>OpenCode; ~hub=>X; a=>WebKit");
    p.click("Edit", 0);
    p.stage.type("b");
    p.click("Cancel", 0);
    CHECK_EQ(p.rules(), "open code=>OpenCode; ~hub=>X; a=>WebKit");
}

TEST("vocabulary: a row with changes stays open") {
    Page p(rules("open code=>; para keet=>"));
    p.stage.type("draft");
    p.click("para keet");
    p.stage.type("OPEN CODE");
    p.enter();
    CHECK(p.note().starts_with("That phrase is already in use.") && p.fields() == "OPEN CODE|");
    for (const auto control : { "Snippets", "open code", "Delete" }) {
        p.click(control);
        CHECK(p.note() == "Save or cancel the current edit first." && p.fields() == "OPEN CODE|");
    }
    // The command line can change the row at the same time.
    (void) p.settings.update([](Settings & s) { s.replacements[1] = { "remote", "Remote" }; });
    p.enter();
    CHECK_EQ(p.note(), "This entry changed elsewhere. Cancel and reopen it.");
    p.escape();
    CHECK(p.fields() == "draft|" && p.rules() == "open code=>; remote=>Remote" && !p.closed);

    // An open row without changes closes on its own. Each list has a draft of its own.
    p.click("remote");
    p.click("Snippets");
    CHECK_EQ(p.fields(), "|");
    p.stage.type("my email");
    p.click("Replacements");
    CHECK_EQ(p.fields(), "draft|");
    p.click("Snippets");
    CHECK_EQ(p.fields(), "my email|");
}

TEST("vocabulary: the open row of a long list") {
    Page p([](Settings & s) {
        for (int i = 0; i < 50; ++i) s.replacements.push_back({ std::format("w{}", i), "x" });
    });
    const Rect bar = p.all("field")[0].rect;
    p.stage.send({ .kind = Event::Kind::scroll, .at = { 500, 400 }, .scroll = { 0, -48 * size::row + 60 } });
    p.click("w48");
    p.stage.advance(1);
    const auto shown = [&] { return p.all("field").size() == 2 && p.all("field")[0].rect.h == bar.h && p.all("field")[0].rect.y > bar.bottom(); };
    CHECK(shown());
    p.stage.send({ .kind = Event::Kind::scroll, .at = { 500, 400 }, .scroll = { 0, 5000 } });
    CHECK(!shown());
    p.stage.type("word");  // The keyboard still writes in the row.
    p.click("Snippets");   // The page shows the row that needs an answer.
    p.stage.advance(1);
    CHECK(shown() && p.fields() == "word|x");

    // The file is read-only, so the text of the user stays.
    ::chmod(p.dir.path.c_str(), 0500);
    p.enter();
    CHECK(p.note() == "Could not save replacements. Try again." && p.fields() == "word|x" && p.settings->replacements[48].find == "w48");
    ::chmod(p.dir.path.c_str(), 0700);
    p.enter();
    CHECK_EQ(p.settings->replacements[48].find, "word");
}

TEST("vocabulary: snippets and texts with several lines") {
    Page p([](Settings & s) { s.snippets = { { "greet", "Hello, and welcome" }, { "address", "Street 1\nCity" } }; });
    p.click("Snippets");
    CHECK_EQ(p.note(), "Say a short phrase to insert a longer passage.");
    p.click("Hello, and welcome");
    p.stage.type("");
    p.enter();
    CHECK(p.note() == "Enter the text to insert." && p.settings->snippets[0].text == "Hello, and welcome");
    p.stage.type("Hello; welcome");
    p.enter();
    CHECK(p.settings->snippets[0] == Snippet{ "greet", "Hello; welcome" } && p.settings->snippets[1].text == "Street 1\nCity");
    p.click("Street 1 City");
    CHECK(p.note() == "This entry has multiple lines. Edit it with the command line." && p.fields() == "|");
}

TEST("vocabulary: terms") {
    Page p(demo);
    p.click("Terms");
    CHECK(p.note() == "Add a name or term, plus any spellings it gets mistaken for." && p.all("row", "No other spellings").size() == 1);
    p.add("Parakeet", "para keet, parakit, Para Keet");
    CHECK_EQ(p.note(), "Saved term: Parakeet");
    p.add("OPENCODE", "open cod");  // The term is in the list, so it gets the new spelling.
    CHECK_EQ(p.terms(), "term,sounds_like\nBlood Hex,blood hacks|bloodex\nOpenCode,open cod\nParakeet,para keet|parakit\n");
    p.click("OpenCode");
    p.stage.type("blood hex");
    p.enter();
    CHECK_EQ(p.note(), "That term already exists.");
    p.stage.type("opencode");
    p.stage.key(key::tab);
    p.stage.type("");
    p.enter();
    CHECK(p.settings->vocabulary[1] == Term{ "opencode", {} } && p.note() == "Saved term: opencode");

    (void) p.settings.update([](Settings & s) {
        while (s.vocabulary.size() < kMaxTerms) s.vocabulary.push_back({ std::format("t{}", s.vocabulary.size()), {} });
    });
    p.add("one more", "");
    CHECK(p.note() == "Could not save vocabulary terms." && p.settings->vocabulary.size() == kMaxTerms);
}

TEST("vocabulary: the replacements tell about the rules of the terms") {
    Page p([](Settings & s) {
        s.vocabulary   = { { "Anomaly Co", { "anomaly company", "a nomaly" } } };
        s.replacements = { { "web kit", "WebKit" }, { "ANOMALY company", "AC" } };
    });
    const auto link = [&] { return p.stage.find("View Terms") ? p.stage.find("View Terms")->value : ""; };
    CHECK_EQ(link(), "2 more from Terms");  // The rule of the user is stronger than the third one.

    // The list does not show these rules, so the note tells where they are.
    p.add("A Nomaly", "x");
    CHECK(p.note() == "That phrase is already managed in Terms. Edit it there or use another phrase." && p.fields() == "A Nomaly|x");
    p.escape();
    p.click("web kit");
    p.stage.type("anomaly co");
    p.enter();
    CHECK(p.note().starts_with("That phrase is already managed in Terms.") && p.settings->replacements[0].find == "web kit");
    p.click("View Terms");
    CHECK_EQ(p.note(), "Save or cancel the current edit first.");
    p.escape();
    p.click("AC");  // A rule can keep a phrase that it has already.
    p.stage.type("ACo");
    p.enter();
    CHECK(p.settings->replacements[1].with == "ACo" && p.settings->replacements[1].find == "ANOMALY company");

    for (size_t i = 2; i-- > 0;) p.click("Delete", i);
    CHECK(link() == "3 rules from Terms" && p.note() == "Set how a name or phrase should be spelled.");
    p.click("Snippets");
    CHECK_EQ(link(), "");
    p.click("Replacements");
    p.click("View Terms");
    CHECK(link().empty() && p.stage.find("Anomaly Co") && p.fields() == "|");
    p.click("Anomaly Co");
    p.stage.key(key::tab);
    p.stage.type("");
    p.enter();
    p.click("Replacements");
    CHECK_EQ(link(), "1 rule from Terms");
    (void) p.settings.update([](Settings & s) { s.vocabulary.clear(); });  // For example from the command line.
    p.stage.advance(0.01);
    CHECK_EQ(link(), "");
}
TEST("vocabulary: a term takes the rules that do the same") {
    const TempFolder dir;
    (void) write_file(dir / "in.csv", "term,sounds_like\nWebKit,web kit\n");
    Page p(rules("open code=>OpenCode; opencode=>opencode-cli; web kit=>WebKit; ~webkit=>WebKit"), { .open = [&](const FilePanel &) { return dir / "in.csv"; } });
    p.click("Terms");
    p.add("OpenCode", "open code, open cod");
    CHECK_EQ(p.rules(), "opencode=>opencode-cli; web kit=>WebKit; ~webkit=>WebKit");
    p.click("Import");
    CHECK(p.later("Processed 1 term(s) (1 new, 2 total)"));
    CHECK_EQ(p.rules(), "opencode=>opencode-cli; ~webkit=>WebKit");
    p.click("Replacements");
    CHECK_EQ(p.stage.find("View Terms")->value, "3 more from Terms");
}
TEST("vocabulary: files") {
    const TempFolder dir;
    std::string      path;
    FilePanel        panel;
    const auto       choose = [&](const FilePanel & asked) { return panel = asked, path; };
    Page             p(demo, { .open = choose, .save = choose });
    p.click("Terms");
    const auto file = [&](std::string_view button, std::string_view name) { path = name.empty() ? "" : dir / name, p.click(button); };

    file("CSV", "out.csv");
    CHECK(p.later("Exported 2 term(s) to CSV") && panel.title == "Export Vocabulary CSV" && panel.name == "vocabulary.csv");
    CHECK_EQ(read_file(path).value_or(""), p.terms());
    file(".hexwords", "out.hexwords");
    CHECK(p.later("Exported 2 term(s) to .hexwords") && panel.title == "Export Vocabulary (.hexwords)" && panel.name == "vocabulary.hexwords");
    file("CSV", "no folder/out.csv");
    CHECK(p.later("Could not export CSV file."));
    file(".hexwords", "no folder/out.hexwords");
    CHECK(p.later("Could not export .hexwords file."));

    (void) write_file(dir / "in.csv", "term,sounds_like\nParakeet,para keet\nopencode,open cod\n");
    file("Import", "in.csv");
    CHECK(p.later("Processed 2 term(s) (1 new, 3 total)") && panel.title == "Import Vocabulary" && panel.types == std::vector<std::string>{ "csv", "hexwords", "json" });
    CHECK_EQ(p.terms(), "term,sounds_like\nBlood Hex,blood hacks|bloodex\nOpenCode,open cod\nParakeet,para keet\n");
    file("Import", "out.hexwords");
    CHECK(p.later("Processed 2 term(s) (0 new, 3 total)"));
    file("Import", "nothing.csv");
    CHECK(p.later("Selected file was not found."));

    file("Import", "");  // A cancel changes nothing.
    p.click("Snippets");
    p.stage.type("a");
    CHECK(!run_until([] { return false; }, 0.05) && p.note() == "Say a short phrase to insert a longer passage.");

    // The window closes while the panel is open.
    bool                  ended = false;
    std::unique_ptr<Page> closed;
    closed = std::make_unique<Page>(demo, VocabularyServices{ .open = [&](const FilePanel &) { return closed.reset(), ended = true, dir / "in.csv"; } });
    closed->click("Terms");
    closed->click("Import");
    CHECK(run_until([&] { return ended; }));
}
TEST("vocabulary: damaged files") {
    const TempFolder dir;
    SettingsStore    settings(dir / "settings.json");
    const auto       import = [&](std::string_view name, std::string_view text) {
        CHECK(write_file(dir / name, text));
        const auto note = import_terms(settings, dir / name);
        return note ? *note : note.error().message;
    };
    CHECK_EQ(import("empty.csv", ""), "No vocabulary terms found in file.");
    CHECK_EQ(import("bad.csv", "term\n\xff\xfe\n"), "Could not read file: invalid utf-8");
    CHECK(import("large.csv", std::string((4 << 20) + 1, 'a')).starts_with("Could not read file: "));
    CHECK(import_terms(settings, dir.path).error().message.starts_with("Could not read file: "));
    CHECK_EQ(import("bad.hexwords", "{ \"terms\": 1 }"), "invalid or unsupported .hexwords v1 JSON");
    CHECK(settings->vocabulary.empty());

    std::string many = "term\n";
    for (int i = 0; i < 700; ++i) many += std::format("word{}\n", i);
    CHECK_EQ(import("many.csv", many), "Processed 500 term(s) (500 new, 500 total)");
}

TEST("vocabulary: the import of the data of Hex") {
    const Later<std::string> note;
    int                      runs = 0;
    const VocabularyServices services{ .import_hex = [&]() -> Task<std::string> { ++runs; co_return co_await note; } };
    Page                     p({}, services);
    p.click("Import Hex");
    p.click("Import Hex");  // It runs one time.
    CHECK(runs == 1 && !p.stage.find("Import Hex")->enabled);
    note.set("Imported 2 replacements from Hex.");
    CHECK(p.later("Imported 2 replacements from Hex.") && p.stage.find("Import Hex")->enabled);
    p.click("Terms");
    CHECK(!p.stage.find("Import Hex"));
    CHECK(!Page().stage.find("Import Hex"));  // Without the data there is no button.

    // The window closes before the end.
    const Later<std::string> late;
    auto                     closed = std::make_unique<Page>(ListPage::Change{}, VocabularyServices{ .import_hex = [&]() -> Task<std::string> { co_return co_await late; } });
    closed->click("Import Hex");
    closed.reset();
    late.set("late");
}

TEST("vocabulary: the bar in all window sizes") {
    for (const float w : { 660.f, 880.f, 1400.f }) {
        Page       p(demo, with_import(), { .size = { w, 600 } });
        const auto rect = [&](std::string_view label) { return p.stage.find(label)->rect; };
        const Rect left = rect("What you say"), right = rect("What to type"), add = rect("Add");
        CHECK(std::abs(left.w - right.w) < 0.01f && left.w > 60 && left.right() < right.x && right.right() < add.x);
        CHECK(rect("Snippets").right() < rect(w < 680 ? "Import" : "Import Hex").x);
    }
}
TEST("vocabulary: the quick find has the keyboard while it is open") {
    Page p;
    p.stage.type("draft");
    p.stage.key(key::k, mod::left_cmd);
    p.stage.type("labs");
    CHECK_EQ(p.stage.find("What you say")->value, "draft");
    p.escape();
    p.stage.type("next");
    CHECK_EQ(p.fields(), "next|");
}

}  // namespace cex
