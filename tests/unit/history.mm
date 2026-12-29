#include "history/history.hpp"
#include "main_window.hpp"

#include "system/clipboard.hpp"

#include <ranges>
#include <sys/stat.h>

namespace cex {
using namespace ui;

namespace {

constexpr std::string_view kShip = "Ship the cross-platform pkg/ui WindowHost migration before release.", kSpoken = "um ship the cross-platform pkg/ui WindowHost migration before the release";
constexpr std::string_view kMetal = "Parakeet runs on Metal while hex_dsp computes log-Mel in 141 microseconds.", kModel = "parakeet-unified-en-0.6b-Q8_0.gguf";

// The dictations in the pictures of Hex 4, the oldest first.
std::vector<Entry> dictations() {
    constexpr int64_t kMinute = 60'000;
    constexpr auto    kKeys   = std::string_view("Right Option holds to dictate and never steals focus from the active editor.");
    const int64_t     now     = now_ms();
    return { { .created_ms = now - 180 * kMinute, .audio_ms = 3450, .asr_ms = 44, .text = kKeys, .app = "dev.zed.Zed", .raw = kKeys, .model = kModel },
             { .created_ms = now - 21 * kMinute, .audio_ms = 4120, .asr_ms = 52, .text = kMetal, .app = "com.tinyspeck.slackmacgap", .raw = kMetal, .model = kModel },
             { .created_ms = now - 95'000, .audio_ms = 2840, .asr_ms = 39, .cleanup_ms = 4, .text = kShip, .app = "ai.opencode", .raw = kSpoken, .model = kModel } };
}

// The newest dictation has a recording.
std::vector<Entry> recorded() {
    auto all         = dictations();
    all.back().audio = "rec-1.wav", all.back().audio_bytes = 96'044;
    return all;
}

struct HistoryTest {
    std::unique_ptr<HistoryStore>    store;
    std::unique_ptr<Models>          models;
    std::unique_ptr<FileTranscriber> files;
    Speech                           speech{ []() -> Result<const EngineLibrary *> { return fail("no engine"); } };
    Player                           player;
    std::vector<std::string>         played, chosen;
    int64_t                          again = 0;  // The dictation that becomes text again.
    std::function<void(Result<uint32_t>)>  done;
    std::function<void(std::string)> import;
    std::optional<Correction>        correction;
    bool                             can_import = false;
    TestWindow                       w;

    explicit HistoryTest(const TestLook & look = {}, const std::vector<Entry> & entries = dictations())
        : w({ { Tab::history, [this](TestWindow & t) { return std::make_unique<HistoryPane>(*store, t.settings, *files, player, actions()); } } }, look,
            [&](TestWindow & t) {
                store  = std::make_unique<HistoryStore>(t.dir / "history.cexlog", t.dir / "recordings");
                models = std::make_unique<Models>(t.settings, Models::Places{ .own = t.dir / "models", .hex = t.dir / "hex", .offers = {}, .loopback = true });
                files  = std::make_unique<FileTranscriber>(speech, *models, FileTranscriber::Hooks{ .load_model = [] {}, .options = [] { return SpeechOptions(); } }, t.dir / "Downloads");
                (void) make_folders(t.dir / "recordings");
                for (const Entry & e : entries) CHECK(store->add(e).has_value() && (e.audio.empty() || write_file(t.dir / "recordings/" + e.audio, std::string(e.audio_bytes, 'x'))));
            }) {
        ::setenv("CEX_CLIPBOARD", "local.cex.test.history", 1);
    }
    HistoryActions actions() {
        return {
            .transcribe        = [this](int64_t id, auto f) { again = id, done = std::move(f); },
            .correction        = [this] { return correction; },
            .forget_correction = [this] { correction.reset(); },
            .can_import        = [this] { return can_import; },
            .import_hex        = [this](auto f) { import = std::move(f); },
            .choose_files      = [this](const FilePanel &) { return chosen; },
            .play              = [this](Player &, const std::string & path) { return played.push_back(path), Result<>{}; },
        };
    }
    // The texts of the rows on the screen.
    std::vector<std::string> rows() {
        w.refresh();
        return w.stage.ui().nodes() | std::views::filter([](const AxNode & n) { return n.role == "row"; }) | std::views::transform(&AxNode::label) | std::ranges::to<std::vector>();
    }
    std::string selected() {
        w.refresh();
        for (const AxNode & n : w.stage.ui().nodes())
            if (n.role == "row" && n.value == "1") return n.label;
        return {};
    }
    History now() const { return store->open().value_or(History()); }
};

std::string diff(std::string_view before, std::string_view after) {
    std::string out;
    for (const auto & [change, word] : word_diff(before, after)) {
        if (!out.empty()) out += ' ';
        out += change == Change::same ? "" : change == Change::removed ? "-" : "+";
        out += word;
    }
    return out;
}

}  // namespace

TEST("the words that the clean-up changed") {
    CHECK_EQ(diff("um ship it now", "Ship it now."), "-um -ship +Ship it -now +now.");
    CHECK_EQ(diff("um we should like ship it", "We should ship it."), "-um -we +We should -like ship -it +it.");
    CHECK_EQ(diff("a b c", "a b c"), "a b c");
    CHECK_EQ(diff("a b", "b a"), "-a b +a");
    CHECK_EQ(diff("", "new  words\n"), "+new +words");
    CHECK_EQ(diff("old", ""), "-old");
    CHECK(word_diff("", "").empty());
    std::string many;
    for (int i = 0; i < 1500; ++i) many += "word ";
    CHECK_EQ(word_diff(many, many).size(), 1000u);
}

TEST("the list, the search, and the selection") {
    HistoryTest t;
    CHECK_EQ(t.rows().size(), 3u);
    CHECK_EQ(t.selected(), kShip);
    t.w.stage.key(key::down);
    CHECK_EQ(t.selected(), kMetal);
    t.w.stage.key(key::end);
    CHECK(t.selected().starts_with("Right Option"));
    t.w.stage.key(key::down);
    CHECK(t.selected().starts_with("Right Option"));
    CHECK(t.w.stage.press(kMetal) && t.selected() == kMetal);

    // A new dictation does not take the selection.
    CHECK(t.store->add({ .created_ms = now_ms(), .audio_ms = 1000, .text = "Hello.", .app = "com.apple.mail" }).has_value());
    CHECK(t.rows().size() == 4 && t.rows()[0] == "Hello." && t.selected() == kMetal);

    // The user types without a click on the field.
    t.w.stage.key(key::k, 0, "m");
    CHECK(t.w.stage.ui().editing());
    CHECK_EQ(t.w.stage.find("Search history")->value, "m");
    CHECK_EQ(join(t.rows(), " | "), std::format("Hello. | {} | {}", kShip, kMetal));  // Mail, migration, and Metal.
    CHECK_EQ(t.selected(), "Hello.");
    t.w.stage.type("metal hex");
    CHECK(t.rows() == std::vector<std::string>({ std::string(kMetal) }));
    t.w.stage.type("nothing like this");
    CHECK(t.rows().empty());
    t.w.stage.pointer(t.w.stage.find("Clear")->rect.center());  // Its tooltip shows, although the field is there too.
    CHECK_EQ(t.w.stage.ui().hovered(), t.w.stage.find("Clear")->id);
    CHECK(t.w.stage.press("Clear") && t.rows().size() == 4 && !t.w.stage.ui().editing());

    // Escape clears the query, leaves the field, and closes the window.
    t.w.stage.key(key::f, mod::left_cmd);
    CHECK(t.w.stage.ui().editing());
    t.w.stage.type("metal");
    t.w.stage.key(key::escape);
    CHECK(t.rows().size() == 4 && !t.w.closed && !t.w.stage.ui().editing());
    t.w.stage.key(key::escape);
    CHECK(t.w.closed);
}

TEST("copy a dictation in each mode") {
    HistoryTest t;
    t.w.stage.key(key::enter);
    CHECK_EQ(clipboard::text(), kShip);
    CHECK(t.w.stage.press("Raw") && t.w.stage.press("Copy") && clipboard::text() == kSpoken);
    t.w.stage.key(key::d, mod::left_cmd);
    CHECK_EQ(t.w.stage.find("Diff")->value, "1");
    t.w.stage.key(key::c, mod::left_cmd);
    CHECK_EQ(clipboard::text(), kShip);
    t.w.stage.key(key::d, mod::left_cmd);
    CHECK_EQ(t.w.stage.find("Final")->value, "1");

    // A cancelled dictation has only the words of the speech model.
    CHECK(t.store->add({ .created_ms = now_ms(), .audio_ms = 1000, .text = "", .raw = "half a thought" }).has_value());
    t.w.stage.key(key::home);
    CHECK_EQ(t.selected(), "half a thought");
    t.w.stage.key(key::enter);
    CHECK_EQ(clipboard::text(), "half a thought");
}

TEST("delete and clear dictations") {
    HistoryTest t;
    t.w.stage.key(key::down);
    t.w.stage.key(key::backspace);
    CHECK_EQ(t.now().totals().entries, 3u);
    t.w.stage.key(key::backspace, mod::left_cmd);
    CHECK_EQ(t.now().totals().entries, 2u);
    CHECK(t.selected().starts_with("Right Option"));
    CHECK(t.w.stage.press("Delete") && t.selected() == kShip);

    // Clear asks first.
    CHECK(t.w.stage.press("Clear…") && !t.w.stage.find("Clear…"));
    t.w.stage.key(key::escape);
    CHECK(!t.w.closed && t.w.stage.press("Clear…") && t.w.stage.press("Cancel") && t.now().totals().entries == 1);
    CHECK(t.w.stage.press("Clear…") && t.w.stage.press("Clear") && t.now().totals().entries == 0);
    CHECK(t.rows().empty() && !t.w.stage.find("Clear…") && !t.w.stage.find("Search history"));

    CHECK(t.w.stage.press("Keep: 7d") && t.w.settings->history_retention == Retention::week);

    // An old file that Cex cannot read stays there until the user deletes the history.
    CHECK(write_file(t.store->path(), "a history of another version") && t.store->add({ .created_ms = now_ms(), .text = "New." }));
    CHECK(t.rows() == std::vector<std::string>({ "New." }) && t.store->unreadable().size() == 1);
    CHECK(t.w.stage.press("Delete") && t.rows().empty() && t.store->unreadable().size() == 1);
    CHECK(t.w.stage.press("Clear…") && t.w.stage.press("Clear") && t.store->unreadable().empty() && !t.w.stage.find("Clear…"));
}

TEST("a transcript that Cex could not save") {
    HistoryTest t;
    const auto  note = [&] {
        t.w.refresh();
        return std::ranges::any_of(t.w.stage.ui().nodes(), [](const AxNode & n) { return n.role == "text" && n.label.starts_with("Could not save transcript to history: "); });
    };
    const auto lose = [&] { return !t.store->add({ .created_ms = now_ms(), .text = "Lost." }).has_value(); };
    const auto open = [&](Tab tab) { t.w.view.open(t.w.stage.ui(), tab); };
    CHECK(!note() && ::chmod(t.store->path().c_str(), 0400) == 0 && lose() && note());
    t.w.stage.key(key::down);  // The next action removes the note.
    CHECK(!note() && t.rows().size() == 3);

    // The page shows an error from the time before it opened, but not twice.
    open(Tab::general);
    CHECK(lose() && !note());
    open(Tab::history);
    CHECK(note());
    open(Tab::general), open(Tab::history);
    CHECK(!note());
}

TEST("dictations without a text") {
    const auto  now = now_ms();
    HistoryTest t({}, { { .created_ms = now - 3000, .audio_ms = 900, .app = "com.apple.mail", .raw = "send it", .model = kModel },
                        { .created_ms = now - 2000, .audio_bytes = 100, .audio_ms = 900, .app = "com.apple.mail", .raw = "until the error", .model = kModel, .audio = "rec-2.wav" },
                        { .created_ms = now - 1000, .audio_bytes = 100, .audio_ms = 900, .app = "com.apple.mail", .model = kModel, .audio = "rec-3.wav" } });
    CHECK_EQ(join(t.rows(), " | "), "(No text) | until the error | send it");
    CHECK(t.w.stage.press("until the error"));
    t.w.stage.key(key::c, mod::left_cmd);
    CHECK_EQ(clipboard::text(), "until the error");
    CHECK(t.w.stage.find("Transcribe again") != nullptr);
    CHECK(t.w.stage.press("send it") && !t.w.stage.find("Transcribe again"));
}

TEST("play a recording and transcribe it again") {
    HistoryTest silent;
    silent.w.stage.key(key::space);
    silent.w.stage.key(key::r, mod::left_cmd);
    CHECK(silent.played.empty() && !silent.again && !silent.w.stage.find("Play"));

    HistoryTest   t({}, recorded());
    const int64_t id = t.now().find("ship", 1)[0].id;
    CHECK(t.w.stage.press("Play") && t.played == std::vector<std::string>{ t.w.dir / "recordings/rec-1.wav" });
    CHECK(t.w.stage.press("Stop") && t.w.stage.find("Play"));
    t.w.stage.key(key::space);
    CHECK(t.played.size() == 2 && t.w.stage.find("Stop"));

    t.w.stage.key(key::r, mod::left_cmd);
    CHECK_EQ(t.again, id);
    t.again = 0;
    CHECK(t.w.stage.press("Transcribe again") && !t.again);  // One at a time.
    CHECK(t.store->retranscribed(id, { .text = "Ship it now.", .raw = "ship it now", .model = "cohere", .asr_ms = 110 }).has_value());
    t.done(110);
    CHECK_EQ(t.selected(), "Ship it now.");
    CHECK(!t.w.stage.find("Transcribe again"));
    t.w.stage.key(key::z, mod::left_cmd);
    CHECK_EQ(t.selected(), kShip);
    CHECK(t.w.stage.press("Transcribe again") && t.again == id);
}

TEST("the new text of a recording can come after the page closed") {
    std::function<void(Result<uint32_t>)> done;
    {
        HistoryTest t({}, recorded());
        t.w.stage.key(key::r, mod::left_cmd);
        done = t.done;
    }
    CHECK(done);
    done(fail("a dictation started"));
}

TEST("transcribe a file") {
    HistoryTest t;
    t.chosen = { t.w.dir / "talk.m4a" };
    CHECK(write_file(t.chosen[0], "x").has_value());
    CHECK(t.w.stage.press("File…") && run_until([&] { return t.files->working(); }, 2));
    t.w.refresh();
    CHECK(t.w.stage.press("Cancel") && !t.files->working());
    t.w.refresh();
    CHECK(!t.w.stage.find("Cancel"));
}

TEST("a correction becomes a rule of the vocabulary") {
    HistoryTest t;
    (void) t.w.settings.update([](Settings & s) { s.replacements = { { .find = "Hexx", .with = "Hex", .whole_word = false }, { .find = "cex", .with = "Cex", .whole_word = true } }; });
    CHECK(!t.w.stage.find("Add"));
    t.correction = { "hexx", "Hexed" };
    t.w.refresh();
    CHECK(t.w.stage.press("Add") && !t.correction);
    CHECK(t.w.settings->replacements == std::vector<Replacement>({ { .find = "cex", .with = "Cex", .whole_word = true }, { .find = "hexx", .with = "Hexed", .whole_word = true } }));
    t.correction = { "a", "b" };
    t.w.refresh();
    CHECK(t.w.stage.press("Dismiss") && !t.correction && t.w.settings->replacements.size() == 2);
}

TEST("an empty history offers the import from Hex") {
    HistoryTest t({}, {});
    CHECK(!t.w.stage.find("Import from Hex"));
    t.can_import = true;
    t.w.refresh();
    CHECK(t.w.stage.press("Import from Hex") && t.import);
    CHECK(t.store->add(dictations()[0]).has_value());
    t.import("Imported 1 transcript from Hex.");
    CHECK(t.rows().size() == 1 && !t.w.stage.find("Import from Hex"));
}

TEST("the quick find opens a dictation") {
    HistoryTest t;
    t.w.stage.key(key::k, mod::left_cmd);
    t.w.stage.type("metal");
    CHECK(t.w.stage.press(kMetal));
    CHECK_EQ(t.selected(), kMetal);
}

TEST("a narrow window shows only the list") {
    HistoryTest t({ .size = { 700, 660 } });
    CHECK(t.rows().size() == 3 && !t.w.stage.find("Raw") && t.w.stage.find("Search"));
    CHECK(t.w.stage.press("Final") && t.w.stage.find("Raw"));
    CHECK(t.w.stage.press("Delete") && t.now().totals().entries == 2);  // The buttons are in the selected row.
}

TEST("10,000 dictations") {
    std::vector<Entry> many;
    const int64_t      start = now_ms() - 10'000LL * 60'000;
    for (int i = 0; i < 10'000; ++i)
        many.push_back({ .created_ms = start + i * 60'000LL, .audio_ms = 3000, .asr_ms = 40, .text = i % 2 ? kShip : kMetal, .app = "com.apple.mail", .raw = kSpoken, .model = kModel });
    HistoryTest t({}, {});
    CHECK(History::append(t.store->path(), many).has_value());
    t.store->changed();
    CHECK_EQ(t.rows().size(), 8u);  // Only what the user sees.
    t.w.stage.key(key::end);
    t.w.stage.advance(1);
    CHECK_EQ(t.selected(), kMetal);
    CHECK_EQ(t.rows().size(), 8u);
    t.w.stage.key(key::page_up);
    t.w.stage.advance(1);
    CHECK_EQ(t.selected(), kShip);  // Seven rows up.
}

TEST("pictures of the History page") {
    const auto demo = [](std::string_view name, const std::function<void(HistoryTest &)> & change, const TestLook & look = {}, const std::vector<Entry> & entries = dictations()) {
        HistoryTest t(look, entries);
        t.w.refresh();
        change(t);
        t.w.refresh();
        t.w.stage.advance(1);
        t.w.picture(name);
    };
    const auto press = [](std::string_view label) { return [label](HistoryTest & t) { CHECK(t.w.stage.press(label)); }; };
    demo("history", [](HistoryTest &) {});
    demo("history-light", [](HistoryTest &) {}, { .dark = false });
    demo("history-diff", press("Diff"));
    demo("history-raw", press("Raw"));
    demo("history-confirm", press("Clear…"));
    demo("history-field", [](HistoryTest & t) { t.w.stage.key(key::f, mod::left_cmd), t.w.stage.type("metal"); });
    demo("history-empty", [](HistoryTest &) {}, {}, {});
    demo("history-error", [](HistoryTest & t) { CHECK(::chmod(t.store->path().c_str(), 0400) == 0 && !t.store->add({ .text = "Lost." })); });
    demo("history-import", [](HistoryTest & t) { t.can_import = true; }, {}, {});
    demo("history-narrow", [](HistoryTest &) {}, { .size = { 700, 660 } }, recorded());
    demo("history-suggestion", [](HistoryTest & t) {
        t.correction = { "window host", "WindowHost" };
        t.chosen     = { t.w.dir / "talk.m4a" };
        CHECK(write_file(t.chosen[0], "x").has_value());
        t.files->add(t.chosen);
    }, {}, recorded());
}

}  // namespace cex
