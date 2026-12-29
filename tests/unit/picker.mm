#include "check.hpp"
#include "picker/picker.hpp"
#include "ui/window.hpp"

#import <AVFoundation/AVFoundation.h>
#import <AppKit/AppKit.h>
#include <ranges>

namespace cex {
namespace {

using Kind   = PickItem::Kind;
using Action = PasteCard::Action;
using ui::Event;
using ui::Stage;

constexpr int64_t kSecond = 1000, kMinute = 60 * kSecond, kDay = 24 * 60 * kMinute;
constexpr KeyCode kReturn = key::enter;

// Noon, so that "one hour ago" is always today.
int64_t noon() {
    time_t t = time(nullptr);
    tm     local{};
    ::localtime_r(&t, &local);
    local.tm_hour = 12, local.tm_min = local.tm_sec = 0;
    return int64_t{ ::mktime(&local) } * 1000;
}
const int64_t kNow = noon();

std::vector<PickItem> samples() {
    return {
        PickItem::dictation({ .created_ms = kNow - kSecond, .audio_ms = 4200, .asr_ms = 68, .text = "Ship the picker with a clean layout.", .raw = "um ship the picker with a clean layout" }, "Ghostty"),
        PickItem::file("/none/shot-1.png", "412 KB", kNow - 3 * kMinute),
        PickItem::file("/none/demo.mp4", "3.4 MB", kNow - 18 * kMinute),
        PickItem::annotation("/none/a.hexannotation", "Tighten the spacing.", "Design Review", 6000, kNow - kDay),
        PickItem::dictation({ .created_ms = kNow - 4 * kDay, .audio_ms = 1500, .text = "Plain note", .raw = " Plain note " }, "Slack"),
        PickItem::file("/none/voice.wav", "80 KB", kNow - 5 * kDay),
    };
}

// The card on a stage, and what it asked for.
struct Shown {
    explicit Shown(std::vector<PickItem> items = samples()) : card(std::move(items), kNow) {
        card.act = [this](Action a, const PickItem & i) {
            static constexpr std::string_view kVerbs[] = { "paste ", "copy ", "open ", "close" };
            asked = std::string(kVerbs[static_cast<size_t>(a)]) + (a == Action::close ? "" : i.text.empty() ? i.title() : i.text);
        };
        card.changed = [this] { stage.send({}); };
    }
    std::string did() { return std::exchange(asked, {}); }
    void        type(std::string_view keys) {
        for (const char c : keys) stage.key(0, 0, std::string(1, c));
    }
    void press_down(ui::Point p, int clicks) {
        stage.pointer(p);
        stage.send({ .kind = Event::Kind::down, .at = p, .clicks = clicks });
        stage.send({ .kind = Event::Kind::up, .at = p });
    }
    [[nodiscard]] bool      shows(std::string_view label) const { return stage.find(label) != nullptr; }
    [[nodiscard]] ui::Point at(std::string_view label) const { return stage.find(label)->rect.center(); }

    std::string asked;
    PasteCard   card;
    PickList &  list = card.list;
    Stage       stage{ [this](ui::Ui & ui) { card.draw(ui, ui.bounds()); }, PasteCard::kSize, PasteCard::theme(), 1 };
};

Task<> keep(std::optional<Preview> & out, Task<Preview> task) { out = co_await std::move(task); }
Preview load(const std::string & path, int side = 64) {
    std::optional<Preview> out;
    start(keep(out, load_preview(path, side)));
    CHECK(run_until([&] { return out.has_value(); }));
    return out.value_or(Preview{});
}
void write_picture(const std::string & path, int w, int h) {
    const std::vector<uint32_t> pixels(static_cast<size_t>(w) * static_cast<size_t>(h), 0xff4080ff);
    NSBitmapImageRep * const    rep = [[NSBitmapImageRep alloc] initWithCGImage:ui::Image::from_rgba(pixels, w).cg()];
    [[rep representationUsingType:NSBitmapImageFileTypePNG properties:@{}] writeToFile:@(path.c_str()) atomically:YES];
}
void write_video(const std::string & path, int w, int h) {
    AVAssetWriter * const writer = [AVAssetWriter assetWriterWithURL:[NSURL fileURLWithPath:@(path.c_str())] fileType:AVFileTypeMPEG4 error:nil];
    AVAssetWriterInput * const input = [AVAssetWriterInput assetWriterInputWithMediaType:AVMediaTypeVideo
                                                                          outputSettings:@{ AVVideoCodecKey : AVVideoCodecTypeH264, AVVideoWidthKey : @(w), AVVideoHeightKey : @(h) }];
    AVAssetWriterInputPixelBufferAdaptor * const frames = [AVAssetWriterInputPixelBufferAdaptor assetWriterInputPixelBufferAdaptorWithAssetWriterInput:input sourcePixelBufferAttributes:nil];
    [writer addInput:input];
    [writer startWriting];
    [writer startSessionAtSourceTime:kCMTimeZero];
    for (int i = 0; i < 3; ++i) {
        CVPixelBufferRef frame = nullptr;
        CVPixelBufferCreate(nullptr, static_cast<size_t>(w), static_cast<size_t>(h), kCVPixelFormatType_32BGRA, nullptr, &frame);
        CHECK(run_until([&] { return input.readyForMoreMediaData; }));
        [frames appendPixelBuffer:frame withPresentationTime:CMTimeMake(i, 30)];
        CVPixelBufferRelease(frame);
    }
    [input markAsFinished];
    [writer finishWritingWithCompletionHandler:^{}];
    CHECK(run_until([&] { return writer.status == AVAssetWriterStatusCompleted; }));
}

// --- The list ---------------------------------------------------------------------------------------------------

TEST("the facts of a dictation, a file, and an annotation") {
    const auto facts = [](uint32_t audio, uint32_t asr) { return PickItem::dictation({ .audio_ms = audio, .asr_ms = asr }, "").facts; };
    CHECK_EQ(facts(4200, 68), "4.2 s audio · Latency 68 ms");
    CHECK_EQ(facts(100, 0), "0.1 s audio");
    CHECK_EQ(facts(0, 1240), "Latency 1.2 s");
    CHECK_EQ(facts(75'000, 0), "1:15 audio");
    CHECK_EQ(facts(0, 0), "");
    const auto raw = [](std::string_view text, std::string_view before) { return PickItem::dictation({ .text = text, .raw = before }, "").raw; };
    CHECK_EQ(raw("Old", "um\told"), "um\told");
    CHECK_EQ(raw("Same text", " Same text\n"), "");
    CHECK_EQ(raw("Text", "  "), "");
    const std::pair<std::string_view, Kind> kinds[] = { { "a.png", Kind::screenshot }, { "a.JPG", Kind::screenshot }, { "a.MP4", Kind::video }, { "a.mov", Kind::video }, { "a.wav", Kind::sound }, { "a.m4a", Kind::sound } };
    for (const auto & [name, kind] : kinds) CHECK(PickItem::file(std::format("/x/{}", name), "", 1).kind == kind);
    const PickItem note = PickItem::annotation("/x/a.hexannotation", "Fix\n the   rim", "Zed", 5000, 1);
    CHECK_EQ(note.title(), "Fix the rim");
    CHECK_EQ(note.facts, "5.0 s");
    CHECK_EQ(note.picture(), "/x/a.hexannotation/contact-sheet.png");
    CHECK_EQ(PickItem::annotation("/x/a.hexannotation", "", "Zed", 0, 1).title(), "Zed");
    CHECK_EQ(PickItem::annotation("/x/a.hexannotation", "", "", 0, 1).title(), "a.hexannotation");
}
TEST("the newest item is first, with its day and its age") {
    auto items = samples();
    std::ranges::reverse(items);
    const PickList list(std::move(items), kNow);
    const std::tuple<std::string_view, std::string_view, std::string_view> rows[] = {
        { "Ship the picker with a clean layout.", "just now", "Today" }, { "shot-1.png", "3m ago", "Today" }, { "demo.mp4", "18m ago", "Today" }, { "Tighten the spacing.", "1d ago", "Yesterday" },
        { "Plain note", "4d ago", "Earlier" },                           { "voice.wav", "5d ago", "Earlier" },
    };
    CHECK_EQ(list.all.size(), std::size(rows));
    for (const auto & [row, want] : std::views::zip(list.all, rows)) {
        CHECK_EQ(row.title, std::get<0>(want));
        CHECK_EQ(row.age, std::get<1>(want));
        CHECK_EQ(row.day, std::get<2>(want));
    }
}
TEST("a filter needs all its words, in any of the texts") {
    PickList   list(samples(), kNow);
    const auto found = [&](std::string_view query, PickScope scope = PickScope::all) {
        list.query = query, list.scope = scope;
        list.filter();
        std::string out;
        for (const PickRow * r : list.shown) out += std::to_string(r - list.all.data());
        return out;
    };
    CHECK_EQ(found(""), "012345");
    CHECK_EQ(list.count(), "6 items");
    CHECK_EQ(found("SLACK plain"), "4");  // The app and the text.
    CHECK_EQ(list.count(), "1 of 6");
    CHECK_EQ(found("um"), "0");           // The text before the clean-up.
    CHECK_EQ(found("design"), "3");       // The destination of the annotation.
    CHECK_EQ(found("3m"), "1");           // The age.
    CHECK_EQ(found("slack ghostty"), "");
    CHECK(!list.row());
    CHECK_EQ(found("", PickScope::dictations), "04");
    CHECK_EQ(found("", PickScope::shots), "15");
    CHECK_EQ(found("", PickScope::videos), "2");
    CHECK_EQ(found("", PickScope::annotations), "3");
    CHECK_EQ(found("demo", PickScope::shots), "");

    // The selection stays on its item while the query changes.
    found("");
    list.selected = 4, list.query = "n";
    list.filter(true);
    CHECK_EQ(list.row()->title, "Plain note");
    list.query = "demo";
    list.filter(true);
    CHECK_EQ(list.row()->title, "demo.mp4");

    CHECK_EQ(list.scopes().size(), 5u);
    CHECK((PickList({}, kNow).scopes() == std::vector{ PickScope::all, PickScope::dictations }));
    CHECK_EQ(PickList({}, kNow).count(), "0 items");
    CHECK_EQ(PickList({ samples()[1] }, kNow).count(), "1 item");
}
TEST("what an app gets for an item") {
    const TempFolder  dir;
    const std::string folder = dir / "sample.hexannotation", sheet = folder + "/contact-sheet.png", bare = dir / "bare.hexannotation";
    const std::string summary = "[hex-annotate 00:03 · App · sample]\nAlign the header.\n";
    CHECK(make_folders(folder) && make_folders(bare) && write_file(sheet, "PNG") && write_file(folder + "/summary.md", summary));
    const auto annotation = [](const std::string & path, std::string words) { return PickItem::annotation(path, std::move(words), "", 0, 1); };
    CHECK((content_of(samples()[0]) == PickContent{ "", "Ship the picker with a clean layout." }));
    CHECK((content_of(samples()[1]) == PickContent{ "/none/shot-1.png", "" }));
    CHECK((content_of(annotation(folder, "words"), "com.tinyspeck.slackmacgap") == PickContent{ sheet, summary }));
    // The folder itself is of no use for an app.
    CHECK((content_of(annotation(bare, "Short spoken note")) == PickContent{ "", "Short spoken note" }));
    CHECK((content_of(annotation(bare, "")) == PickContent{}));
    // A terminal cannot show the picture.
    CHECK((content_of(annotation(folder, "words"), "com.apple.Terminal") == PickContent{ "", sheet + "\n" + summary }));
    CHECK((content_of(annotation(bare, "words"), "com.mitchellh.ghostty") == PickContent{ "", "words" }));
    CHECK(write_file(folder + "/summary.md", "See " + sheet));
    CHECK((content_of(annotation(folder, ""), "com.mitchellh.ghostty") == PickContent{ "", "See " + sheet }));
    CHECK(write_file(folder + "/summary.md", "\xff\xfe"));
    CHECK((content_of(annotation(folder, "words")) == PickContent{ sheet, "words" }));
}

// --- The previews -----------------------------------------------------------------------------------------------

TEST("previews of good and bad files") {
    const TempFolder dir;
    write_picture(dir / "wide.png", 300, 100);
    const Preview wide = load(dir / "wide.png");
    CHECK((wide.pixels == ui::Size{ 300, 100 }));
    CHECK((wide.image.pixels() == ui::Size{ 64, 21 }));

    CHECK(write_file(dir / "empty.png", "") && write_file(dir / "damaged.png", "not a picture") && make_folders(dir / "folder.png"));
    CHECK(::symlink((dir / "wide.png").c_str(), (dir / "link.png").c_str()) == 0);
    // The header of a picture that needs 160 MB.
    CHECK(write_file(dir / "huge.png", std::string_view("\x89PNG\r\n\x1a\n\0\0\0\x0dIHDR\0\0\x1f\x40\0\0\x13\x88\x08\x06\0\0\0\x92\xfd\xe0\xc5", 33)));
    for (const char * name : { "missing.png", "empty.png", "damaged.png", "folder.png", "link.png", "huge.png", "damaged.mp4" }) {
        if (std::string_view(name) == "damaged.mp4") CHECK(write_file(dir / name, "not a video"));
        CHECK(!load(dir / name).image);
    }
}
TEST("the preview of a video is its first frame") {
    const TempFolder dir;
    write_video(dir / "a.mp4", 128, 72);
    const Preview video = load(dir / "a.mp4");
    CHECK((video.pixels == ui::Size{ 128, 72 }));
    CHECK((video.image.pixels() == ui::Size{ 64, 36 }));
}

// --- The view ---------------------------------------------------------------------------------------------------

TEST("keys that move the selection") {
    Shown s;
    CHECK_EQ(s.list.selected, 0u);
    const std::tuple<KeyCode, std::string_view, size_t> steps[] = {
        { key::up, "", 0 },      { key::down, "", 1 }, { 38, "j", 2 },        { 40, "k", 1 },     { key::page_down, "", 5 },
        { key::down, "", 5 },    { key::page_up, "", 0 }, { key::end, "", 5 }, { key::home, "", 0 },
    };
    for (const auto & [code, text, want] : steps) {
        s.stage.key(code, 0, std::string(text));
        CHECK_EQ(s.list.selected, want);
    }
    CHECK_EQ(s.did(), "");
}
TEST("keys that paste, copy, and open") {
    Shown s;
    s.stage.key(kReturn);
    CHECK_EQ(s.did(), "paste Ship the picker with a clean layout.");
    s.stage.key(31, mod::left_cmd);  // ⌘O. A dictation has no file.
    CHECK_EQ(s.did(), "");
    // ⇥ shows the text before the clean-up, and then the actions use it.
    s.stage.key(key::tab);
    CHECK_EQ(s.stage.find("Raw")->value, "1");
    s.stage.key(kReturn, mod::left_cmd);
    CHECK_EQ(s.did(), "paste um ship the picker with a clean layout");
    s.stage.key(key::c, mod::left_cmd);
    CHECK_EQ(s.did(), "copy um ship the picker with a clean layout");
    CHECK(s.shows("Copied") && !s.shows("Copy"));
    CHECK(!run_until([&] { return s.shows("Copy"); }, 0.9) && run_until([&] { return s.shows("Copy"); }, 1));
    s.stage.key(key::tab);
    s.stage.key(kReturn);
    CHECK_EQ(s.did(), "paste Ship the picker with a clean layout.");

    s.stage.key(key::down);
    s.stage.key(31, mod::left_cmd);
    CHECK_EQ(s.did(), "open shot-1.png");
    s.stage.key(key::tab);  // This row has only one text.
    CHECK(!s.shows("Raw"));
    s.type("4");
    CHECK_EQ(s.did(), "paste Tighten the spacing.");
    s.type("9");  // No such row.
    CHECK(s.did().empty() && s.list.query.empty());
    s.stage.key(18, mod::left_opt, "1");  // The user still holds the shortcut of the picker.
    CHECK_EQ(s.did(), "");
}
TEST("keys that filter") {
    Shown s;
    s.stage.key(key::left);
    CHECK(s.list.scope == PickScope::all);
    s.stage.key(key::right);
    CHECK(s.list.scope == PickScope::dictations && s.list.shown.size() == 2);
    s.stage.key(key::left);

    // "/" starts the search. Then the keys go to the text field.
    s.type("/");
    CHECK(s.stage.ui().editing() && s.list.query.empty());
    s.type("1");
    s.stage.key(key::left);
    s.stage.key(key::home);
    CHECK(s.did().empty() && s.list.scope == PickScope::all);
    s.stage.type("plain sl");
    CHECK_EQ(s.list.row()->title, "Plain note");
    s.stage.key(key::down);
    s.stage.key(kReturn);
    CHECK_EQ(s.did(), "paste Plain note");
    // The first Escape clears the search, and the second one closes the picker.
    s.stage.key(key::escape);
    CHECK(s.did().empty() && s.list.query.empty() && s.list.shown.size() == 6 && !s.stage.ui().editing());
    s.stage.key(key::escape);
    CHECK_EQ(s.did(), "close");

    // Any other letter starts a search with this letter.
    s.type("ü");
    s.type("s");
    CHECK(s.stage.ui().editing());
    s.stage.key(key::escape);
    s.stage.key(1, 0, "s");
    CHECK(s.list.query == "s" && s.stage.ui().editing());
    s.stage.type("shot");
    s.press_down(s.at("shot-1.png"), 1);
    CHECK(!s.stage.ui().editing());
    s.stage.key(key::backspace);
    CHECK(s.list.query == "sho" && s.stage.ui().editing());
}
TEST("the pointer selects, pastes, filters, and opens") {
    Shown s;
    s.press_down(s.at("shot-1.png"), 1);
    CHECK(s.list.selected == 1 && s.did().empty());
    s.press_down(s.at("shot-1.png"), 2);
    CHECK_EQ(s.did(), "paste shot-1.png");
    CHECK(s.stage.press("Open"));
    CHECK_EQ(s.did(), "open shot-1.png");
    s.stage.click(s.at("Show in Finder"));
    CHECK_EQ(s.did(), "open shot-1.png");
    CHECK(s.stage.press("Copy"));
    CHECK_EQ(s.did(), "copy shot-1.png");
    CHECK(s.stage.press("Annotations"));
    CHECK(s.list.scope == PickScope::annotations && s.list.shown.size() == 1 && s.stage.find("Annotations")->value == "1");
    CHECK(s.stage.press("Paste"));
    CHECK_EQ(s.did(), "paste Tighten the spacing.");
    CHECK(s.stage.press("All"));
    CHECK(!s.shows("Open"));
    CHECK(s.stage.press("Raw"));
    CHECK(s.stage.press("Paste"));
    CHECK_EQ(s.did(), "paste um ship the picker with a clean layout");
    CHECK(s.stage.press("Cleaned"));
    CHECK(s.stage.press("Paste"));
    CHECK_EQ(s.did(), "paste Ship the picker with a clean layout.");

    s.stage.click(s.at("Type to filter"));
    CHECK(s.stage.ui().editing());
    s.stage.type("nothing like this");
    CHECK(s.list.shown.empty() && s.stage.press("Clear filter"));
    CHECK(s.list.query.empty() && s.list.shown.size() == 6 && !s.stage.ui().editing());
}
TEST("the header of a day covers the row below it") {
    auto items = samples();
    for (int i = 6; i < 14; ++i) items.push_back(PickItem::dictation({ .created_ms = kNow - i * kDay, .text = std::format("Extra {}", i) }, ""));
    Shown           s(std::move(items));
    const ui::Point first = s.at("Ship the picker with a clean layout."), header{ first.x, 48 + 10 };
    s.stage.key(key::down);
    s.stage.pointer(first);
    s.stage.send({ .kind = Event::Kind::scroll, .at = first, .scroll = { 0, -60 } });
    s.press_down(header, 2);
    CHECK(s.list.selected == 1 && s.did().empty());
    s.press_down({ header.x, 48 + 34 }, 1);
    CHECK_EQ(s.list.selected, 0u);
    // The list follows the selection.
    CHECK(!s.shows("Extra 13"));
    s.stage.key(key::end);
    s.stage.advance(1);
    CHECK(s.shows("Extra 13"));
}
TEST("a press beside the card closes the picker") {
    Shown s;
    Stage stage([&](ui::Ui & ui) { s.card.draw(ui, { 40, 30, PasteCard::kSize.w, PasteCard::kSize.h }); }, { 780, 596 }, PasteCard::theme(), 1);
    stage.click({ 300, 300 });
    CHECK_EQ(s.did(), "");
    stage.click({ 20, 20 });
    CHECK_EQ(s.did(), "close");
}
TEST("a card without items, and changes of the list") {
    Shown none({});
    none.stage.key(key::down);
    none.stage.key(key::end);
    none.stage.key(key::tab);
    none.stage.key(kReturn);
    none.stage.key(key::c, mod::left_cmd);
    CHECK_EQ(none.did(), "");
    none.stage.key(key::escape);
    CHECK_EQ(none.did(), "close");
    // A preview arrives after the first frame.
    const TempFolder dir;
    write_picture(dir / "a.png", 400, 300);
    Shown s({ PickItem::file(dir / "a.png", "1 KB", kNow) });
    int   changes  = 0;
    s.card.changed = [&] { ++changes; };
    CHECK(run_until([&] { return changes == 2; }));  // The small one for the list, and the large one.
    // The card can end while a preview loads.
    { Shown gone({ PickItem::file(dir / "a.png", "1 KB", kNow) }); }
    CHECK(!run_until([] { return false; }, 0.05));
}

// --- The picker -------------------------------------------------------------------------------------------------

struct Desk {
    TempFolder               dir;
    HistoryStore             history{ dir / "history.cexlog", dir / "recordings" };
    std::vector<PickItem>    captures;
    std::vector<std::string> pasted;
    PastePicker              picker{ history,
                        { .captures   = [this] { return captures; },
                          .paste_text = [this](std::string text, const AppInfo &) { pasted.push_back("text " + text); },
                          .paste_file = [this](std::string path, const AppInfo &) { pasted.push_back("file " + file_name(path)); } },
                        false };
    NSPasteboard *           board = [NSPasteboard pasteboardWithUniqueName];
    Desk() { ::setenv("CEX_CLIPBOARD", board.name.UTF8String, 1); }
    ~Desk() {
        ::unsetenv("CEX_CLIPBOARD");
        [board releaseGlobally];
    }
    void        dictate(int64_t at_ms, std::string_view text) { CHECK(history.add({ .created_ms = at_ms, .text = text, .app = "com.example.notes" }).has_value()); }
    void        ask(Action a, const PickItem & item) const { picker_card()->act(a, item); }
    PasteCard * picker_card() const { return const_cast<PastePicker &>(picker).card(); }
    std::string next() {
        CHECK(run_until([&] { return !pasted.empty(); }));
        if (pasted.empty()) return "";
        const std::string first = pasted.front();
        pasted.erase(pasted.begin());
        return first;
    }
};

TEST("the picker shows the newest items and pastes one of them") {
    Desk d;
    CHECK(!d.picker.open() && !d.picker.is_open());
    const int64_t now = now_ms();
    for (int i = 0; i < 40; ++i) d.dictate(now - (40 - i) * kMinute, std::format("Note {}", i));
    d.dictate(now - kSecond, "   ");
    d.captures = { PickItem::file("/none/shot.png", "1 KB", now - 90 * kSecond) };
    CHECK(d.picker.toggle() && d.picker.is_open());
    const PickList & list = d.picker_card()->list;
    CHECK_EQ(list.all.size(), 32u);
    CHECK(list.all[0].title == "Note 39" && list.all[1].title == "shot.png" && list.all[0].item.app == "Notes");
    d.ask(Action::paste, list.all[2].item);
    d.ask(Action::paste, list.all[3].item);  // The picker is closed when this arrives.
    CHECK_EQ(d.next(), "text Note 38");
    CHECK(!d.picker.is_open() && !run_until([&] { return !d.pasted.empty(); }, 0.1));
    CHECK(d.picker.toggle());
    CHECK(d.picker.toggle() && !d.picker.is_open());
}
TEST("a copy keeps the picker open") {
    Desk d;
    d.dictate(now_ms(), "Copy me");
    CHECK(d.picker.open());
    d.ask(Action::copy, d.picker_card()->list.all[0].item);
    CHECK(run_until([&] { return [[d.board stringForType:NSPasteboardTypeString] isEqualToString:@"Copy me"]; }));
    CHECK(d.picker.is_open());
    d.ask(Action::close, {});
    CHECK(run_until([&] { return !d.picker.is_open(); }));
}
TEST("a short press pastes the newest item") {
    Desk d;
    CHECK(!d.picker.paste_latest() && !run_until([&] { return !d.pasted.empty(); }, 0.05));
    const int64_t     now    = now_ms();
    const std::string folder = d.dir / "a.hexannotation";
    CHECK(make_folders(folder) && write_file(folder + "/contact-sheet.png", "PNG") && write_file(folder + "/summary.md", "Summary"));
    d.captures = { PickItem::annotation(folder, "Move the button", "", 0, now - 20 * kSecond) };
    d.dictate(now - 30 * kSecond, "Older");
    d.dictate(now - kSecond, "  ");
    CHECK(d.picker.paste_latest());
    CHECK_EQ(d.next(), "file contact-sheet.png");
    CHECK_EQ(d.next(), "text Summary");
    d.dictate(now - 10 * kSecond, "Newer");
    d.picker.paste_latest();
    CHECK_EQ(d.next(), "text Newer");
    d.captures.push_back(PickItem::file("/none/shot.png", "", now - 5 * kSecond));
    d.picker.paste_latest();
    CHECK_EQ(d.next(), "file shot.png");
    // The user keeps no history, so only the picker knows the last dictation.
    d.picker.remember("Not in the history");
    d.picker.paste_latest();
    CHECK_EQ(d.next(), "text Not in the history");
    d.captures.push_back(PickItem::file("/none/later.png", "", now_ms() + kMinute));
    d.picker.paste_latest();
    CHECK_EQ(d.next(), "file later.png");
}

}  // namespace
}  // namespace cex
