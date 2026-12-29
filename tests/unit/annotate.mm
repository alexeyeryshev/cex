#include "annotate/annotate.hpp"
#include "annotate/command.hpp"
#include "annotate/folder.hpp"
#include "annotate/ink.hpp"
#include "annotate/island.hpp"
#include "annotate/narration.hpp"
#include "annotate/sketch.hpp"
#include "annotate/stills.hpp"
#include "annotate/summary.hpp"
#include "base/cf.hpp"
#include "base/files.hpp"
#include "fake_opencode.hpp"
#include "paste_fakes.h"
#include "recording/movie_writer.hpp"

#import <AVFoundation/AVFoundation.h>
#include <ranges>
#include <sys/stat.h>
#include <thread>

namespace cex {
using namespace annotate;
namespace {

// The members are x, y, and the time, as in the files.
annotate::Stroke stroke(int64_t t0, int64_t t1, std::initializer_list<int64_t> pts, std::string tool = "freehand") {
    annotate::Stroke s{ .t0 = t0, .t1 = t1, .fw = 400, .fh = 300, .color = "#FF5A5F", .width = 3, .tool = std::move(tool) };
    for (auto p = pts.begin(); p != pts.end(); p += 3) s.points.push_back({ static_cast<int32_t>(p[0]), static_cast<int32_t>(p[1]), p[2] });
    return s;
}
Event  click(int64_t t, std::string detail = {}, int64_t x = 0, int64_t y = 0) { return { .t = t, .kind = "click", .x = x, .y = y, .detail = std::move(detail) }; }
bool   near(double a, double b) { return std::abs(a - b) < 0.0001; }
auto   times(const Annotation & a) { return a.keyframes | std::views::transform(&Keyframe::t) | std::ranges::to<std::vector>(); }
auto   frames(const Annotation & a) { return join(a.marks | std::views::transform([](const Mark & m) { return m.frame.empty() ? "-" : m.frame.substr(13, 2); }), " "); }
Result<Package> parse(std::string_view text) { return parse_package(text); }

constexpr std::string_view kSample =
    R"({"version":1,"id":"chart-note","createdAtMs":1777000000123,"durationMs":3200,"target":{"mode":"window","app":"Example","displayId":1,"frame":{"x":0,"y":0,"width":400,"height":300,"scale":1}},)"
    R"("transcript":{"source":"hex","text":"Move this","segments":[{"t0":400,"t1":1050,"text":"Move this"}],"words":[{"t0":400,"t1":650,"text":"Move"},{"t0":700,"t1":1050,"text":"this"}]},)"
    R"("strokes":[{"t0":600,"t1":790,"fw":400,"fh":300,"pts":[1000,2000,0,5000,2000,190]}],)"
    R"("marks":[{"id":"m1","strokes":[0],"t0":600,"t1":790,"boxNorm":[0.1,0.2,0.5,0.2],"shape":"line","description":"underline","frame":"frames/frame-01.png"}],)"
    R"("events":[],"keyframes":[{"index":1,"t":790,"reason":"mark","file":"frames/frame-01.png","event":"underline","markId":"m1"}],)"
    R"("contactSheet":"contact-sheet.png","video":"recording.mp4","videoOffsetMs":120,"audio":"audio.wav",)"
    R"("audioStoppedAtMs":3000,"destination":{"session":"example-session","title":"Example","via":"chosen"}})";

}  // namespace

TEST("a package keeps all members, also those of a later version") {
    const auto p = parse(kSample).value();
    const Annotation & a = p.annotation;
    CHECK(!p.wrapped && a.id == "chart-note" && a.created_at_ms == 1'777'000'000'123 && a.duration_ms == 3200 && a.target.app == "Example" && a.target.frame.width == 400 && a.target.display_id == 1);
    CHECK(a.transcript->words[1].text == "this" && a.strokes[0].points == std::vector<Dot>{ { 1000, 2000, 0 }, { 5000, 2000, 190 } } && a.marks[0].box == Box{ 0.1, 0.2, 0.5, 0.2 });
    CHECK(a.keyframes[0].mark_id == "m1" && a.video_offset_ms == 120 && a.audio_stopped_at_ms == 3000 && a.destination->via == "chosen");
    CHECK(parse(to_json(p)).value().annotation == a);

    constexpr std::string_view later = R"({"formatVersion":1,"annotation":{"version":1,"id":"w","target":{"zoom":[1.50, 2]},"future_field":{"x": 1e2}},"outerExtra":"k\u0065ep"})";
    auto q = parse(later).value();
    CHECK(q.extra == std::vector<Unknown>{ { "outerExtra", R"("k\u0065ep")" } } && q.annotation.extra == std::vector<Unknown>{ { "future_field", R"({"x": 1e2})" } });
    q.annotation.destination = { .session = "ses_1", .sent_at_ms = 5 };
    CHECK_EQ(to_json(q), R"({"formatVersion":1,"annotation":{"version":1,"id":"w","createdAtMs":0,"durationMs":0,)"
                         R"("target":{"mode":"window","app":"","title":"","displayId":0,"frame":{"x":0,"y":0,"width":0,"height":0,"scale":1},)"
                         R"("url":"","bundleId":"","zoom":[1.50, 2]},"strokes":[],"marks":[],"events":[],"keyframes":[],)"
                         R"("contactSheet":"","video":"","videoOffsetMs":0,"audio":"","audioStoppedAtMs":0,"cleanFrames":[],)"
                         R"("destination":{"session":"ses_1","title":"","via":"","sentAtMs":5,"server":""},"pinned":false,"future_field":{"x": 1e2}},"outerExtra":"k\u0065ep"})");
}

TEST("the reader knows the names and the forms of old files") {
    const auto a = parse(R"({"id":"x","created_at_ms":7,"target":{"windowTitle":"W","bundle_id":"b","app":null},"marks":[{"id":"m","box_norm":{"y1":0.5,"x1":1,"note":[{}]},"t1":2}],"autocrop":null,
        "events":[{"t":1,"kind":"key","shortcut":"⌘S","raw":{"a": 1}},{"t":2,"kind":"click","x":12.6,"y":-3,"detail":"D","app":"no"}],
        "clean_frames":["a"],"audioStoppedAtMs":null,"transcript":null})").value().annotation;
    CHECK(a.created_at_ms == 7 && a.target.title == "W" && a.target.bundle_id == "b" && a.target.app.empty() && a.marks[0].box == Box{ 0, 0, 1, 0.5 } && !a.autocrop && !a.transcript);
    CHECK(parse(R"({"cleanFrames":"frames/one.png"})").value().annotation.clean_frames == std::vector<std::string>{ "frames/one.png" });
    CHECK(a.events[0].detail == "⌘S" && a.events[0].raw_json == R"({"a": 1})" && a.events[1].detail == "D" && a.events[1].x == 13 &&
          a.events[1].y == -3 && a.clean_frames == std::vector<std::string>{ "a" });
    const std::pair<std::string_view, std::string_view> bad[] = {
        { "[]", "annotation manifest must be a JSON object" },
        { "", "annotation manifest must be a JSON object" },
        { R"({"id":5})", "invalid annotation JSON" },
        { R"({"version":2})", "invalid annotation JSON" },
        { R"({"id":"x"} 1)", "unexpected trailing JSON data" },
        { R"({"id":"x","durationMs":-1})", "invalid annotation JSON" },
        { R"({"id":"x","new":tru})", "invalid annotation JSON" },
        { R"({"id":"x","new":[1,}})", "invalid annotation JSON" },
        { R"({"id":"x","new":[1)", "invalid annotation JSON" },
        { R"({"id":"x","new":"\)", "invalid annotation JSON" },
        { R"({"id":"x","target":{"frame":{"width":1e999}}})", "invalid annotation JSON" },
        { R"({"formatVersion":2,"annotation":{}})", "unsupported annotation formatVersion" },
        { R"({"formatVersion":"1"})", "invalid formatVersion" },
        { R"({"formatVersion":1})", "missing annotation" },
        { R"({"annotation":{}})", "missing formatVersion" },
        { R"({"formatVersion":1,"annotation":{"id":"x")", "invalid annotation payload" },
        { R"({"formatVersion":1,"annotation":{},"a":})", "malformed package JSON" },
        { R"({"formatVersion":1,"annotation":{"strokes":[{"t0":0,"t1":1,"pts":[1000,2000,0,5000]}]}})", "invalid annotation payload" },
        { R"({"formatVersion":1,"annotation":{"strokes":[{"pts":[1000,10001,0]}]}})", "invalid annotation payload" },
        { R"({"formatVersion":1,"annotation":{"marks":[{"boxNorm":[0,0,1]}]}})", "invalid annotation payload" },
    };
    for (const auto & [text, error] : bad) CHECK_EQ(parse(text).error_or(Error{}).message, error);
    CHECK(!parse(std::string(100'000, '[')) && !parse(R"({"a":)" + std::string(100'000, '[')));
}

TEST("a folder is complete when its manifest is there") {
    const TempFolder dir;
    for (const std::string_view good : { "frames/frame-01.png", "recording.mp4" }) CHECK(safe_path(good));
    for (const std::string_view bad : { "", "../a.png", "a/../b.png", "/abs.png", "a\\b.png", "a//b.png", "./a.png", "a:b.png", "a\n", "a/" }) CHECK(!safe_path(bad));
    const std::string name = new_folder_name(1'777'000'000'123);
    CHECK(name.size() == 60 && name.starts_with("1777000000123-") && name.ends_with(".hexannotation") && name != new_folder_name(1'777'000'000'123));

    const auto put = [&](std::string_view folder, std::string id, int64_t created, std::string title, bool media, bool pinned, std::string_view file = "") {
        const Package p{ .annotation = { .id = std::move(id), .created_at_ms = created, .duration_ms = 5000, .target = { .app = "Example", .title = std::move(title) },
                                         .video = media ? "recording.mp4" : "", .audio = media ? "audio.wav" : "", .pinned = pinned } };
        if (file.empty()) return void(CHECK(publish(dir / folder, p).has_value()));
        CHECK(make_folders(dir / folder).has_value() && write_file(std::format("{}/{}", dir / folder, file), to_json(p)).has_value());
    };
    put("list/a.hexannotation/", "one", 100, "Published", true, false);
    CHECK(read_folder(dir / "list/a.hexannotation").value().annotation.target.title == "Published" && list_folder(dir / "list/a.hexannotation").size() == 1);
    put("list/dup.scrawl", "dup", 1000, "Old", false, false, "scrawl.json");
    put("list/new.hexannotation", "dup", 1100, " New ", true, false);
    put("list/newer.hexannotation", "newest", 1500, "Newest", true, true);
    put("list/part.hexannotation", "part", 1200, "Part", false, false, "scrawl.json");  // Without annotation.json it is not complete.
    put("list/noid.hexannotation", " ", 1200, "", false, false);
    CHECK(::symlink((dir / "list/a.hexannotation").c_str(), (dir / "list/z.hexannotation").c_str()) == 0);
    const auto list = find_annotations(dir / "list");
    CHECK_EQ(join(list | std::views::transform(&Found::id), " "), "newest dup one");
    CHECK(list[0].pinned && list[0].has_video && list[1].summary == "New" && !list[1].legacy && list[1].dir == dir / "list/new.hexannotation");
    CHECK(pick(list, "latest")->id == "newest" && pick(list, "du")->id == "dup" && pick(list, "one")->id == "one" && !pick(list, "x") && !pick({}, "latest"));
    CHECK_EQ(read_folder(dir / "list/noid.hexannotation").error().message, "annotation id is missing");
    CHECK_EQ(read_folder(dir / "list/part.hexannotation/").error().message, "annotation manifest not found");
    CHECK_EQ(read_folder(dir / "list/z.hexannotation").error().message, "annotation directory cannot be a symlink");
    CHECK_EQ(publish(dir / "list/z.hexannotation", {}).error().message, "annotation directory cannot be a symlink");
    CHECK(publish(dir / "bad.hexannotation", { .annotation = { .id = "x", .video = "../x" } }).has_value());
    CHECK_EQ(read_folder(dir / "bad.hexannotation").error().message, "invalid asset path");

    const int64_t day = 86'400'000, now = 100 * day;
    const auto    item = [&](std::string id, int64_t age, bool legacy = false, bool pinned = false) {
        return Found{ .id = id, .dir = "/x/" + id, .created_ms = now - age * day, .legacy = legacy, .has_video = true, .has_audio = true, .pinned = pinned };
    };
    const Expired old  = expired(std::vector{ item("fresh", 1), item("media", 4), item("old", 12), item("pinned", 20, false, true), item("legacy", 20, true), item("later", -2) }, now, 3, 10);
    CHECK(old.folders == std::vector<std::string>{ "/x/old" } && old.media == std::vector<std::string>{ "/x/media/recording.mp4", "/x/media/audio.wav" });
}

TEST("a stroke gets the name of its shape") {
    auto line = stroke(600, 790, { 0, 0, 0, 5000, 5, 95, 10000, 0, 190 }), bent = stroke(1, 2, { 0, 0, 0, 5000, 3000, 1, 10000, 0, 2 }), coarse = bent;
    simplify(line, 10), simplify(bent, 10), simplify(coarse, 5000);
    CHECK(line.points == std::vector<Dot>{ { 0, 0, 0 }, { 10000, 0, 190 } } && bent.points.size() == 3 && coarse.points.size() == 2);

    const auto shape = [](std::initializer_list<annotate::Stroke> s) {
        const auto marks = group_marks(s);
        CHECK_EQ(marks.size(), 1u);
        return std::format("{}: {}", marks[0].shape, marks[0].description);
    };
    CHECK_EQ(shape({ stroke(0, 1, { 1000, 9000, 0, 8000, 9000, 100 }) }), "line: underline");
    CHECK_EQ(shape({ stroke(0, 1, { 5000, 1000, 0, 5000, 8000, 100 }) }), "line: vertical line");
    CHECK_EQ(shape({ stroke(0, 1, { 1000, 1000, 0, 5000, 5000, 100 }) }), "line: diagonal line");
    CHECK_EQ(shape({ stroke(0, 1, { 7000, 5000, 0, 6414, 6414, 20, 5000, 7000, 40, 3586, 6414, 60, 3000, 5000, 80, 3586, 3586, 100, 5000, 3000, 120, 6414, 3586, 140, 7000, 5000, 160 }) }),
             "circle: circled area");
    CHECK_EQ(shape({ stroke(0, 1, { 2000, 2000, 0, 8000, 2000, 40, 8000, 6000, 80, 2000, 6000, 120, 2000, 2000, 160 }) }), "rect: boxed area");
    CHECK_EQ(shape({ stroke(0, 1, { 5000, 5000, 0 }) }), "dot: point");
    CHECK_EQ(shape({ stroke(0, 1, { 1000, 1000, 0, 4000, 5000, 1, 5000, 1000, 2 }) }), "freehand: sketch");
    CHECK_EQ(shape({ stroke(0, 1, { 1000, 1000, 0 }, "arrow") }), "arrow: arrow");
    CHECK_EQ(shape({ stroke(0, 1, { 1000, 5000, 0, 6000, 5000, 1 }), stroke(2, 3, { 5500, 4500, 0, 6000, 5000, 1, 5500, 5500, 2 }) }), "arrow: arrow");
    CHECK_EQ(shape({ stroke(0, 1, { 1000, 1000, 0, 5000, 5000, 1 }), stroke(2, 3, { 1000, 5000, 0, 5000, 1000, 1 }) }), "cross: crossed lines");

    const auto marks = group_marks(std::vector{ stroke(600, 790, { 1000, 2000, 0, 5000, 4000, 190 }), stroke(900, 1000, { 4000, 3000, 0, 7000, 5000, 100 }),
                                                stroke(5000, 6000, { 1000, 1000, 0, 3000, 3000, 200 }), stroke(5000, 6000, { 1000, 1000, 0 }, "laser") });
    CHECK(marks.size() == 2 && marks[0].id == "m1" && marks[0].strokes == std::vector<uint64_t>{ 0, 1 } && marks[0].t0 == 600 && marks[0].t1 == 1000 && marks[0].box == Box{ 0.1, 0.2, 0.7, 0.5 });
    CHECK(marks[1].id == "m2" && marks[1].strokes == std::vector<uint64_t>{ 2 } && marks[1].t1 == 6000);

    CHECK(!crop_around(std::vector<Mark>{ { .box = { 0, 0, 1, 1 } } }, {}) && !crop_around({}, std::vector{ click(500, "", 10001, 5000), click(500) }));
    const auto corner = crop_around(std::vector<Mark>{ { .box = { 0.05, 0.05, 0.15, 0.15 } } }, {}).value(), middle = crop_around({}, std::vector{ click(500, "", 5000, 5000) }).value();
    CHECK(corner.x0 == 0 && corner.y0 == 0 && near(corner.x1, 0.35) && near(corner.y1, 0.28) && near(middle.x0 + middle.x1, 1) && near(middle.y0 + middle.y1, 1));
}

TEST("each mark gets a picture, and clicks get the rest") {
    const std::pair<int64_t, size_t> budgets[] = { { 0, 6 }, { 20'000, 6 }, { 39'999, 6 }, { 40'000, 7 }, { 60'000, 8 }, { 140'000, 12 }, { 9'999'999, 12 } };
    for (const auto & [duration, n] : budgets) CHECK_EQ(keyframe_budget(duration), n);

    Annotation clicks{ .duration_ms = 30'000, .events = { click(1000, "Go"), click(2000), click(3000), click(4000), click(5000), click(6000), click(7000) } };
    describe(clicks);
    CHECK(times(clicks) == std::vector<int64_t>{ 1000, 2000, 3000, 4000, 5000, 6000 } && clicks.keyframes[0].event == "Go" && clicks.keyframes[1].event == "click" &&
          clicks.keyframes[5].file == "frames/frame-06.png");
    Annotation nothing{ .duration_ms = 8000 };
    describe(nothing);
    CHECK(times(nothing) == std::vector<int64_t>{ 4000 } && nothing.keyframes[0].reason == "overview" && nothing.keyframes[0].index == 1);

    // Marks that end at nearly the same time share a picture. A chain of such marks does not.
    Annotation chain{ .duration_ms = 5000, .events = { click(1500, "tap"), click(720, "near") } };
    for (int64_t t : { 0, 300, 360, 400, 710 }) chain.strokes.push_back(stroke(t, t, { t * 20, 0, 0 }));
    for (size_t i = 0; i < chain.strokes.size(); ++i) chain.strokes[i].points[0].y = static_cast<int32_t>(i % 2 * 9000);  // Far from each other.
    describe(chain);
    CHECK(times(chain) == std::vector<int64_t>{ 300, 710 } || times(chain) == std::vector<int64_t>{ 300, 710, 1500 });
    CHECK_EQ(frames(chain), "01 01 02 02 02");

    Annotation many{ .duration_ms = 20'000, .events = { click(17'000), click(19'000) } };
    for (int64_t i = 0; i < 15; ++i) many.strokes.push_back(stroke(i * 1300, i * 1300 + 50, { i % 2 * 9000, 0, 0 }));
    describe(many);
    CHECK(many.marks.size() == 15 && many.keyframes.size() == 15 && many.marks[14].frame == "frames/frame-15.png");
}

TEST("a picture shows its own ink") {
    Annotation a{ .duration_ms = 12'000, .contact_sheet = "contact-sheet.png" };
    a.strokes = { stroke(100, 200, { 500, 500, 0, 1500, 500, 100 }), stroke(2000, 2100, { 500, 1500, 0, 2500, 1500, 100 }, "arrow"), stroke(4000, 4100, { 500, 2500, 0, 2500, 3500, 100 }, "rect"),
                  stroke(8000, 8100, { 500, 6500, 0, 3500, 6500, 100 }, "highlight"), stroke(7600, 7680, { 500, 8500, 0, 2500, 8500, 100 }, "laser"),
                  stroke(7600, 7679, { 500, 8500, 0, 2500, 8500, 100 }, "laser") };
    describe(a);
    const auto stills = stills_of(a);
    const auto tools  = [&](size_t i) { return join(stills[i].strokes | std::views::transform(&annotate::Stroke::tool), " "); };
    CHECK(a.marks.size() == 4 && stills.size() == 4 && a.marks[1].shape == "arrow" && a.marks[2].shape == "rect");
    CHECK_EQ(tools(0), "freehand");
    CHECK_EQ(tools(1), "arrow");
    CHECK_EQ(tools(3), "highlight laser");  // The other laser line is gone since one millisecond.
    CHECK(stills[2].badges.size() == 1 && stills[2].badges[0].label == "m3" && stills[2].badges[0].box == Box{ 0.05, 0.25, 0.25, 0.35 } && stills[2].t == 4100 && stills[2].crop.x1 < 0.5);

    drop_missing(a, [](const Keyframe & k) { return k.index != 1; });
    CHECK(a.keyframes.size() == 3 && a.keyframes[0].index == 2);
    CHECK_EQ(frames(a), "- 02 03 04");
    drop_missing(a, [](const Keyframe &) { return false; });
    CHECK(a.keyframes.empty());
    CHECK_EQ(frames(a), "- - - -");
}

TEST("the words go to the picture that was on the screen") {
    annotate::Transcript t;
    add_piece(t, { .text = "Move this. Make it's edge crisp.", .words = { { 80, 240, "Move" }, { 320, 560, "this." }, { 1200, 1440, "Make" },
                  { 1520, 1680, "it" }, { 1680, 1760, "'s" }, { 1500, 2000, "edge" }, { 2080, 2400, "crisp." } } }, 200, 3000);
    CHECK(!t.estimated && t.words.size() == 7 && t.words[0].t0 == 280 && t.words[5].t0 == 1880 && t.segments.size() == 2);
    CHECK(t.segments[0].text == "Move this." && t.segments[0].t1 == 760 && t.segments[1].text == "Make it's edge crisp." && t.segments[1].t0 == 1400 && t.segments[1].t1 == 2600);

    Annotation a{ .duration_ms = 3000, .transcript = t,
                  .strokes = { stroke(400, 600, { 1000, 1000, 0, 2000, 1000, 200 }), stroke(1600, 1750, { 5000, 5000, 0, 6000, 5000, 150 }), stroke(2200, 2400, { 7000, 2000, 0, 8000, 2000, 200 }) } };
    describe(a);
    CHECK_EQ(join(a.keyframes | std::views::transform(&Keyframe::said), " | "), "Move this. | Make it's edge | crisp.");
    const std::string text = summary(a, "/x");
    CHECK(text.contains("- #1 (0:00) “Move this.”\n- #2 (0:01) “Make it's edge”\n- #3 (0:02) “crisp.”\n") && !text.contains("\n“Move this."));
    CHECK(to_json(Package{ .annotation = a }).contains(R"("said":"Move this.")"));
    drop_missing(a, [](const Keyframe & k) { return k.index != 2; });
    CHECK_EQ(join(a.keyframes | std::views::transform(&Keyframe::said), " | "), "Move this. | Make it's edge crisp.");

    // A model without word times: the length of a word gives its time.
    annotate::Transcript plain;
    add_piece(plain, { .text = " aa bbbb. cc " }, 1000, 900);
    CHECK(plain.estimated && plain.text == "aa bbbb. cc" && plain.segments.size() == 2 && plain.words.size() == 3);
    CHECK(plain.words[0].t0 == 1000 && plain.words[0].t1 == 1200 && plain.words[1].t1 == 1700 && plain.words[2].t1 == 1900);
    CHECK_EQ(spread_words("第一。 (two “three” ) ,four", 0, 10).segments.back().text, "(two “three”) ,four");
}

TEST("the audio has the clock of the capture") {
    Narration                voice;
    const std::vector<float> block(320, 0.5f);
    CHECK_EQ(voice.stopped_at(5000), 0);
    voice.add(block, 300);
    CHECK(voice.start_ms() == 280 && voice.end_ms() == 300);
    voice.add(block, 325);  // A late block follows the block before.
    CHECK(voice.end_ms() == 320 && voice.stopped_at(1000) == 0 && voice.stopped_at(1900) == 320);
    voice.add(block, 4000);  // The microphone was away.
    CHECK(voice.end_ms() == 4000 && voice.audio()[640] == 0 && voice.audio().back() == 0.5f);
    const TempFolder dir;
    CHECK(voice.write(dir / "a.wav").has_value());
    const auto back = read_audio(dir / "a.wav").value();
    CHECK(back.size() == 64'000 && back[280 * 16 - 1] == 0 && back[280 * 16] > 0.49f && back[320 * 16] == 0);
    Narration late;
    late.add(block, 10);
    CHECK_EQ(late.start_ms(), 0);
    late.add(std::vector<float>(Narration::kMaxSamples), 600'020);
    CHECK(late.audio().size() == Narration::kMaxSamples && late.stopped_at(700'000) == 600'000 && late.stopped_at(600'000) == 0);
}

TEST("the summary is the text for the agent") {
    Annotation a = parse(kSample).value().annotation;
    CHECK_EQ(summary(a, "chart-note"),
             "[hex-annotate 0:03 · Example · chart-note]\nFor session: Example (example-session)\nOpen contact-sheet.png and frames/ in that folder before changing anything: the marks and words only "
             "make sense on the images, which can show more than the text does.\nAudio stopped at 0:03; the rest of this capture has no audio.\n- #1 (0:00) underline\n“Move this”\n");
    // Text from other apps cannot look like a part of the summary.
    a = { .duration_ms = 3'723'000, .target = { .app = "A[p]p\n", .title = std::string(250, 'x'), .url = "https://a\tb" },
          .transcript = annotate::Transcript{ .text = "  [hex-annotate 0:01 · Fake · /x]\nkeep [mid]\n[also" },
          .events = { { 9000, "scroll" }, { 100, "app", 0, 0, "Mail" }, { 700, "app_change" }, { 9500, "app_change", 0, 0, "Notes" }, { 650, "click", 4200, -3100 } },
          .contact_sheet = "", .audio_stopped_at_ms = 3'723'000,
          .autocrop = Box{ 0, 0.1, 0.35, 0.28 }, .destination = Destination{ .session = "ses_1" } };
    a.keyframes = { { .index = 1, .t = 500, .reason = "overview", .file = "f1" }, { .index = 2, .t = 8000, .reason = "click", .event = "Save (button)", .said = "Press it", .mark_id = "m2" } };
    a.marks     = { { .id = "m1", .strokes = { 0, 1 }, .t0 = 9, .box = { 0, 0, 0.5, 0.25 }, .shape = "circle", .frame = "f1" },
                    { .id = "m2", .strokes = { 1 }, .t0 = 5, .shape = "flag", .frame = "f1", .label = "Buy" } };
    const std::string head = "[hex-annotate 62:03 · A\\[p\\]p “" + std::string(199, 'x') + "…” · /f]\nFor session: ses_1 (ses_1) · page https://a b\nOpen frames/ in that folder", rest =
        "Audio stopped at 1:02:03; the rest of this capture has no audio.\nCropped to: x 0.00–0.35, y 0.10–0.28\n  · 0:00 app: Mail\n- #1 (0:00) overview\n  ① flagged this moment over “Buy”\n"
        "  ② circled region x 0.00–0.50, y 0.00–0.25 (2 strokes)\n"
        "  · 0:00 switched app\n- #2 (0:08) ⚑ “Press it”\n  · 0:09 switched to Notes\n";
    const std::string text = summary(a, "/f");
    CHECK(text.starts_with(head));
    CHECK_EQ(text.substr(text.find("Audio")), rest);
    a.keyframes[1].said.clear(), a.keyframes[1].mark_id.clear();
    CHECK(summary(a, "/f").ends_with("- #2 (0:08) Save (button)\n  · 0:09 switched to Notes\n“\\[hex-annotate 0:01 · Fake · /x] keep [mid] \\[also”\n"));
    a.keyframes[1].said = "x", a.keyframes.erase(a.keyframes.begin());
    CHECK(summary(a, "/f").ends_with("\n  · 0:00 app: Mail\n  · 0:00 switched app\n- #2 (0:08) [Save] “x”\n  · 0:09 switched to Notes\n"));
    a.keyframes.clear(), a.transcript.reset(), a.autocrop.reset(), a.audio_stopped_at_ms = 0;
    CHECK(summary(a, "/f").ends_with("https://a b\n· 0:00 app: Mail\n· 0:00 clicked (x 0.42, y -0.31)\n· 0:00 switched app\n· 0:09 scrolled\n· 0:09 switched to Notes\n"));
}

// --- The ink ----------------------------------------------------------------------------------------------------------

TEST("the pen draws while Shift is down") {
    Pen pen({ 1000, 500 });
    pen.move({ 100, 100 }, 0);
    pen.press({ 100, 100 }, 5), pen.release({ 100, 100 }, 9);  // The app below gets this click.
    CHECK(pen.shapes(9).empty() && pen.clicks().size() == 1 && pen.clicks()[0].t == 5 && pen.clicks()[0].x == 1000 && pen.clicks()[0].y == 2000 && pen.mode() == Pen::Mode{});
    pen.modifiers(mod::left_shift, 10);
    CHECK(pen.shapes(10).size() == 1);  // A dot at the pointer.
    pen.move({ 102, 100 }, 20);
    CHECK(pen.mode().held && !pen.mode().draws);  // A hand that rests moves a little.
    pen.move({ 110, 100 }, 30);
    CHECK(pen.mode().draws && pen.shapes(30).size() == 2);
    pen.move({ 110.5f, 100 }, 35);  // Too near.
    pen.key(40);                    // A key does not end a stroke.
    pen.press({ 150, 100 }, 50);    // No click: the hand draws.
    pen.move({ 200, 100 }, 130);
    pen.modifiers(0, 150);
    CHECK(pen.clicks().size() == 1 && pen.strokes().size() == 1);
    const annotate::Stroke s = pen.strokes()[0];
    CHECK(s.t0 == 30 && s.t1 == 150 && s.fw == 1000 && s.fh == 500 && s.color == "#FF3B30" && s.width == 4.5 && s.tool == "freehand");
    CHECK(s.points == std::vector<Dot>{ { 1000, 2000, 0 }, { 1100, 2000, 0 }, { 2000, 2000, 100 } });

    // The ink stays for a moment and fades.
    const auto alpha = [&](int64_t now) { return pen.shapes(now).empty() ? 0.f : pen.shapes(now)[0].color.a; };
    CHECK(alpha(150) == 1 && alpha(800) == 1 && near(alpha(1125), 0.25) && pen.moves() && alpha(1450) == 0 && !pen.moves() && pen.strokes().size() == 1);
    pen.modifiers(mod::right_shift, 2000), pen.move({ 300, 100 }, 2010), pen.clear();
    CHECK(pen.strokes().empty() && pen.clicks().empty() && !pen.mode().draws);
}

TEST("the pen knows when Shift means something else") {
    const auto draws = [](Pen & pen, int64_t now) {
        pen.move({ 10, 10 }, now), pen.move({ 50, 50 }, now + 10);
        return pen.mode().draws;
    };
    Pen pen({ 100, 100 }, mod::left_shift | mod::left_cmd);  // The keys of the shortcut that starts the capture.
    pen.modifiers(mod::left_shift, 1);
    CHECK(!draws(pen, 10));
    pen.modifiers(0, 30), pen.modifiers(mod::left_shift, 40);
    CHECK(draws(pen, 50));
    pen.modifiers(mod::left_shift | mod::left_cmd, 70);  // A shortcut.
    CHECK(!pen.mode().draws && !draws(pen, 80));
    pen.modifiers(mod::left_shift, 100);
    CHECK(!draws(pen, 110));
    pen.modifiers(0, 120), pen.modifiers(mod::left_shift, 130);
    CHECK(!pen.handle({ .kind = ui::Event::Kind::key, .mods = mod::left_shift, .key = key::a }, 140));  // A capital letter.
    CHECK(!pen.mode().held && !draws(pen, 150));
    pen.modifiers(0, 200), pen.modifiers(mod::left_shift, 210);
    CHECK(draws(pen, 220));
    pen.move({ 120, 50 }, 240);  // The pointer leaves the screen.
    CHECK(!pen.mode().draws && pen.strokes().size() == 2);
    pen.move({ 90, 50 }, 250), pen.move({ 80, 50 }, 260);
    CHECK(pen.mode().draws);
}

TEST("the pen button, the shortcut, and the laser") {
    Pen pen({ 100, 100 });
    pen.lock(true, 0);
    pen.move({ 10, 10 }, 5), pen.move({ 40, 40 }, 9);
    CHECK(pen.mode().locked && !pen.mode().draws);
    pen.press({ 40, 40 }, 10), pen.move({ 60, 40 }, 20), pen.modifiers(mod::left_opt, 25);  // The stroke stays ink.
    CHECK(pen.mode().draws && !pen.mode().laser);
    pen.release({ 70, 40 }, 30);
    CHECK(!pen.mode().draws && pen.mode().laser && pen.strokes().size() == 1 && pen.strokes()[0].points.back() == Dot{ 7000, 4000, 20 } && pen.clicks().empty());
    pen.press({ 10, 10 }, 40), pen.move({ 50, 10 }, 100), pen.release({ 50, 10 }, 110);
    CHECK(pen.strokes().size() == 2 && pen.strokes()[1].laser() && pen.strokes()[1].color == "#FF2930");
    CHECK(pen.shapes(110).size() == 11 && pen.shapes(500).size() == 11 && pen.shapes(520).size() == 1);  // Glow, body, and core go after 420 ms, and the ink is still there.
    pen.press({ 10, 10 }, 600), pen.lock(false, 610);
    CHECK(pen.strokes().size() == 3 && pen.strokes()[2].points.size() == 1 && !pen.mode().locked);  // A dot.

    // The shortcut always draws ink, because Option can be a part of it.
    pen.modifiers(mod::left_opt | mod::left_shift, 700), pen.hold(true, 710);
    pen.move({ 10, 50 }, 720), pen.move({ 50, 50 }, 730);
    CHECK(pen.mode().draws && !pen.mode().laser && pen.mode().held);
    pen.hold(false, 740);
    CHECK(pen.strokes().size() == 4 && !pen.strokes()[3].laser() && !pen.mode().draws);
    pen.modifiers(0, 750), pen.modifiers(mod::left_shift, 760), pen.move({ 10, 80 }, 770), pen.move({ 50, 80 }, 780);
    pen.modifiers(mod::left_shift | mod::left_opt, 790);  // Another tool is another stroke.
    CHECK(pen.strokes().size() == 5 && !pen.mode().draws);
    pen.move({ 60, 80 }, 800), pen.move({ 80, 80 }, 810);
    CHECK(pen.mode().draws && pen.mode().laser);

    // A long stroke keeps its form with fewer points.
    Pen scribble({ 1000, 1000 });
    scribble.lock(true, 0), scribble.press({ 0, 0 }, 0);
    for (int i = 1; i < 4000; ++i) scribble.move({ float(i % 1000), float(i / 1000 * 100) }, i);
    scribble.release({ 999, 300 }, 4000);
    const auto & dots = scribble.strokes()[0].points;
    CHECK(dots.size() > 750 && dots.size() <= 1501 && dots.front() == Dot{ 0, 0, 0 } && dots.back() == Dot{ 9980, 3000, 3998 });
}

// --- The pictures -----------------------------------------------------------------------------------------------------

namespace {
// One picture of a screen that changes its color each second: red, green, blue.
Cf<CMSampleBufferRef> screen_frame(rec::Pixels size, int64_t ms, rec::Nanos at) {
    constexpr uint32_t kColors[] = { 0xffff0000, 0xff00ff00, 0xff0000ff };
    CVPixelBufferRef   pixels    = nullptr;
    CVPixelBufferCreate(nullptr, size_t(size.w), size_t(size.h), kCVPixelFormatType_32BGRA, (__bridge CFDictionaryRef)@{ (id)kCVPixelBufferIOSurfacePropertiesKey : @{} }, &pixels);
    CVPixelBufferLockBaseAddress(pixels, 0);
    std::fill_n(static_cast<uint32_t *>(CVPixelBufferGetBaseAddress(pixels)), CVPixelBufferGetDataSize(pixels) / 4, kColors[ms / 1000 % 3]);
    CVPixelBufferUnlockBaseAddress(pixels, 0);
    CMVideoFormatDescriptionRef format = nullptr;
    CMVideoFormatDescriptionCreateForImageBuffer(nullptr, pixels, &format);
    const CMSampleTimingInfo timing{ kCMTimeInvalid, CMTimeMake(at.count(), 1'000'000'000), kCMTimeInvalid };
    CMSampleBufferRef        sample = nullptr;
    CMSampleBufferCreateReadyWithImageBuffer(nullptr, pixels, format, &timing, &sample);
    CFRelease(format), CVPixelBufferRelease(pixels);
    return Cf<CMSampleBufferRef>(sample);
}
void make_movie(const std::string & path, rec::Pixels size, int seconds) {
    const auto       movie = rec::MovieWriter::create(path, { .size = size, .frame_rate = 30 }).value();
    const rec::Nanos start = rec::host_now();
    for (int64_t t = 0; t < seconds * 1000; t += 100) {
        const auto sample = screen_frame(size, t, start + std::chrono::milliseconds(t));
        CHECK(run_until([&] { return movie->add(rec::Track::video, sample.get()).value(); }));
    }
    CHECK(movie->finish().has_value());
}
// The color of a pixel as 0xRRGGBB. The position is from 0 to 1.
struct Colors {
    explicit Colors(const ui::Image & image) : w(size_t(image.pixels().w)), h(size_t(image.pixels().h)), rgba(w * h) {
        const Cf<CGColorSpaceRef> srgb(CGColorSpaceCreateWithName(kCGColorSpaceSRGB));
        const Cf<CGContextRef>    c(CGBitmapContextCreate(rgba.data(), w, h, 8, w * 4, srgb.get(), uint32_t(kCGImageAlphaPremultipliedLast)));
        if (image) CGContextDrawImage(c.get(), CGRectMake(0, 0, double(w), double(h)), image.cg());
    }
    [[nodiscard]] ui::Color at(double x, double y) const {
        const uint32_t v = rgba.at(size_t(y * double(h)) * w + size_t(x * double(w)));
        return { float(v & 255) / 255, float(v >> 8 & 255) / 255, float(v >> 16 & 255) / 255 };
    }
    size_t                w, h;
    std::vector<uint32_t> rgba;
};
bool red(ui::Color c) { return c.r > 0.8f && c.g < 0.35f && c.b < 0.35f; }
bool green(ui::Color c) { return c.g > 0.7f && c.r < 0.35f && c.b < 0.35f; }
bool blue(ui::Color c) { return c.b > 0.7f && c.r < 0.35f && c.g < 0.35f; }
}  // namespace

TEST("a still has the ink and the number of its mark") {
    const auto  frame = ui::Image::draw({ 400, 200 }, 1, [](ui::Canvas & c) { c.fill(ui::Rect{ 0, 0, 200, 200 }, ui::rgb(0x00ff00)), c.fill(ui::Rect{ 200, 0, 200, 200 }, ui::rgb(0x0000ff)); }, true);
    const Still still{ .strokes = { stroke(0, 1, { 5000, 1000, 0, 5000, 9000, 1 }) }, .badges = { { "2", { 0.7, 0.4, 0.9, 0.6 } } } };
    const Colors all(draw_still(frame, still));
    CHECK(all.w == 400 && all.h == 200 && green(all.at(0.25, 0.5)) && blue(all.at(0.95, 0.9)) && red(all.at(0.5, 0.5)) && green(all.at(0.49, 0.5)));
    const auto dark = [](ui::Color c) { return c.r < 0.25f && c.g < 0.25f && c.b < 0.25f; };
    const ui::Point badge{ 0.7f * 400 - 13, 0.4f * 200 - 13 };  // Outside of the corner of the mark.
    CHECK(dark(all.at((badge.x - 7) / 400, badge.y / 200)) && blue(all.at((badge.x - 16) / 400, badge.y / 200)));

    Still part = still;
    part.crop  = { 0.5, 0, 1, 1 };
    const Colors half(draw_still(frame, part));
    CHECK(half.w == 200 && half.h == 200 && blue(half.at(0.1, 0.9)) && red(half.at(0.002, 0.5)));
    const ui::Image large = ui::Image::draw({ 2400, 1200 }, 1, [](ui::Canvas & c) { c.fill(ui::Rect{ 0, 0, 2400, 1200 }, ui::rgb(0x00ff00)); }, true);
    CHECK(draw_still(large, {}).pixels() == ui::Size(1920, 960));

    const Cell         one{ "1", frame };
    const Colors       sheet(draw_sheet(std::vector(5, one), "title"));
    CHECK(sheet.w == 3 * 572 + 12 && sheet.h == 48 + 2 * 327 + 12 && green(sheet.at(0.1, 0.3)) && blue(sheet.at(0.3, 0.3)) && dark(sheet.at(0.9, 0.9)));
    CHECK(draw_sheet(std::vector(200, one), "title").pixels().h <= 4096 && !draw_sheet({}, "title"));
}

TEST("the pictures come from the movie") {
    const TempFolder dir;
    make_movie(dir / "recording.mp4", { 320, 200 }, 3);
    CHECK(make_folders(dir / "frames").has_value());
    Annotation a{ .id = "id", .duration_ms = 3500, .events = { click(700, "Red"), click(1700, "Green"), click(3400, "Blue") } };  // The movie starts after 200 ms, and ends before the last click.
    describe(a);
    const auto draw = [&](StillJob job, std::stop_token stop = {}) {
        std::optional<Drawn> out;
        start([](auto job, auto stop, auto & out) -> Task<> { out = co_await draw_stills(std::move(job), stop); }(std::move(job), stop, out));
        CHECK(run_until([&] { return out.has_value(); }, 20));
        return out.value_or(Drawn{});
    };
    const StillJob job{ .video = dir / "recording.mp4", .folder = dir.path, .title = a.id, .video_offset_ms = 200, .stills = stills_of(a) };
    const Drawn    drawn = draw(job);
    CHECK_EQ(join(drawn.files, " "), "frames/frame-01.png frames/frame-02.png frames/frame-03.png");
    const auto color = [&](std::string_view file) { return Colors(ui::Image::load(dir / file)).at(0.05, 0.05); };
    CHECK(drawn.sheet && red(color("frames/frame-01.png")) && green(color("frames/frame-02.png")) && blue(color("frames/frame-03.png")));
    CHECK(ui::Image::load(dir / kContactSheet).pixels() == ui::Size(2 * 572 + 12, 48 + 2 * 327 + 12));

    std::stop_source stop;
    stop.request_stop();
    CHECK(draw(job, stop.get_token()).files.empty());
    StillJob gone = job;
    gone.video    = dir / "none.mp4";
    CHECK(draw(gone).files.empty() && !draw(gone).sheet);
    gone = job, gone.folder = dir / "none";  // A full disk behaves like this folder.
    CHECK(draw(gone).files.empty());
}

// --- The island -------------------------------------------------------------------------------------------------------

namespace {
using Show = Island::Show;

// An island without a window. `did` tells what the controls did.
struct Glass {
    std::vector<std::string> did;
    Island                   island{ false };
    ui::Stage                stage{ [this](ui::Ui & ui) { island.draw(ui); }, { 648, 520 }, ui::make_theme(true), 1 };

    Glass() {
        const auto say = [this](std::string what) { return [this, what] { did.push_back(what); }; };
        island.elapsed = [] { return 83'000; };
        island.stop = say("stop"), island.discard = say("discard"), island.copy = say("copy"), island.inspect = say("inspect"),
        island.undo = say("undo"), island.forget = say("forget"), island.closed = say("closed");
        island.pen      = [this](bool on) { did.push_back(on ? "pen on" : "pen off"); };
        island.send     = [this](const router::Session & to, bool always) { did.push_back(std::format("send {}{}", to.id, always ? " always" : "")); };
        island.remember = [this](size_t scope, size_t target) { did.push_back(std::format("remember {} {}", scope, target)); };
    }
    void show(Island::State state) { island.show(std::move(state)), stage.advance(1); }
    // Returns what the controls did after a press.
    std::string press(std::string_view label) {
        CHECK(stage.press(label));
        stage.advance(0.5);
        return take();
    }
    std::string key(KeyCode k, Mods mods = 0) {
        stage.key(k, mods), stage.advance(0.5);
        return take();
    }
    std::string take() { return join(std::exchange(did, {}), ", "); }
    bool        has(std::string_view label) const { return stage.find(label) != nullptr; }
    // The place of a control on the glass: "107/38" is 38 points wide and starts 107 points after the left end.
    std::string place(std::string_view label) const {
        const auto * n = stage.find(label);
        return n ? std::format("{:.0f}/{:.0f}", n->rect.x - island.shape().rect.x, n->rect.w) : "none";
    }
    float width() const { return island.shape().rect.w; }
};

const std::vector<router::Session> kOpen{ { "s1", "Fix the layout of the settings page", "/Users/dev/code/web-app" }, { "s2", "Work", "/Users/dev/code/work" },
                                          { "s3", "", "/Users/dev/code/a-folder" }, { "s4", "Docs", "/Users/dev/docs" }, { "s5", "Release", "/Users/dev/release" },
                                          { "s6", "Six", "/Users/dev/six" }, { "s7", "Seven", "/Users/dev/seven" }, { "s8", "Eight", "/Users/dev/eight" }, { "s9", "Nine", "/Users/dev/nine" } };
constexpr std::string_view kSaid = "Move this button to the right side, please";
const Island::State        kAsk{ .show = Show::saved, .text = std::string(kSaid), .sessions = kOpen, .suggested = "s1", .reason = "Site rule",
                                 .place = router::ScopeOption{ .scope = router::Scope::site, .pattern = "github.com/acme/web-app", .label = "github.com/acme/web-app" } };
Island::Rule               rule_of(bool saved) {
    return { .scopes  = { { router::Scope::site, "github.com/acme/web-app", "github.com/acme/web-app", "This page and pages under it", "", true },
                          { router::Scope::site, "github.com", "github.com", "The whole site", {} },
                          { router::Scope::app, "com.apple.finder", "Finder", "Any window of this app", "com.apple.finder" } },
             .targets = { { false, "s1", "Fix the layout", "This session, always" }, { true, "/Users/dev/code/web-app", "web-app", "Newest session in ~/code/web-app" } },
             .saved   = saved };
}
}  // namespace

TEST("the island has the size of its content") {
    const TempFolder  dir;
    const std::string picture = dir / "sheet.png";
    CHECK(ui::Stage([](ui::Ui & ui) { ui.canvas().fill(ui.bounds(), ui::rgb(0x00ff00)); }, { 100, 64 }, ui::make_theme(true)).save_png(picture).has_value());
    // The numbers come from pictures of the reference app. A control takes the pointer up to the middle of the gap, and the last one up to the end of the glass and past it.
    using Places = std::vector<std::pair<std::string_view, std::string_view>>;
    const auto same = [&](Island::State state, float width, const Places & places, std::string_view press = {}) {
        Glass glass;
        glass.show(state);
        if (!state.picture.empty()) CHECK(run_until([&] { return glass.stage.send({}), glass.has("Open Contact Sheet"); })), glass.stage.advance(1);
        if (!press.empty()) glass.press(press), glass.stage.advance(1);
        const Island::Shape now = glass.island.shape();
        CHECK_EQ(now.rect.w, width);
        CHECK(now.rect == ui::Rect((648 - width) / 2, 34, width, 44) && now.radius == 22 && now.alpha == 1);
        for (const auto & [label, place] : places) CHECK_EQ(std::format("{} {}", label, glass.place(label)), std::format("{} {}", label, place));
    };
    same({ .show = Show::recording }, 228, { { "Draw", "107/38" }, { "Finish", "145/38" }, { "Discard Recording", "187/57" } });
    same({ .show = Show::recording }, 258, { { "Discard", "107/82" }, { "Keep", "189/85" } }, "Discard Recording");
    same({ .show = Show::processing, .text = "Processing…" }, 138, { { "Close", "none" } });  // With a spinner.
    same({ .show = Show::error, .text = "Couldn't start recording" }, 236, { { "Close", "195/57" } });
    same({ .show = Show::saved, .text = std::string(kSaid), .detail = "OpenCode offline", .picture = picture }, 456, { { "Copy", "330/85" }, { "Close", "415/57" } });
    same({ .show = Show::saved, .text = "Saved", .detail = "Checking OpenCode…", .picture = picture }, 322, { { "Copy", "196/85" }, { "Close", "281/57" } });
    Island::State ask = kAsk;
    ask.picture       = picture;
    same(ask, 560, { { "Copy", "179/38" }, { "Send", "217/269" }, { "Choose Session", "486/33" }, { "Close", "519/57" } });
    same({ .show = Show::sent, .text = "Sent to Fix the layout", .undo = 12s, .rule = rule_of(false) }, 398, { { "Always…", "183/89" }, { "Undo", "272/85" }, { "Close", "357/57" } });
    same({ .show = Show::sent, .text = "Sent to Docs", .rule = rule_of(true) }, 266, { { "Always…", "132/93" }, { "Close", "225/57" } });
    same({ .show = Show::sent, .text = "Sent to Docs" }, 138, { { "Close", "none" } });
}
TEST("the controls of the island") {
    Glass g;
    g.show({ .show = Show::recording });
    CHECK(g.press("Draw") == "pen on" && g.press("Finish") == "stop");
    g.island.show_pen({ .locked = true });
    CHECK_EQ(g.press("Draw"), "pen off");
    CHECK(g.press("Discard Recording").empty() && g.has("Keep") && !g.has("Finish"));
    CHECK(g.press("Keep").empty() && !g.has("Keep") && g.has("Finish"));
    g.press("Discard Recording"), g.stage.advance(3);
    CHECK(g.has("Discard"));
    g.stage.advance(1);  // No answer means "Keep".
    CHECK(!g.has("Discard") && g.has("Finish"));
    g.press("Discard Recording");
    CHECK_EQ(g.press("Discard"), "discard");

    // A click that is meant for the last state has no effect on the next one.
    g.island.show(kAsk), g.stage.advance(0.04);
    const ui::Rect send = g.stage.find("Send") ? g.stage.find("Send")->rect : ui::Rect();
    g.stage.click(send.center());
    CHECK(g.take().empty());
    g.stage.advance(1);
    g.stage.click(g.stage.find("Send")->rect.center());
    CHECK_EQ(g.take(), "send s1");
    CHECK(g.press("Copy") == "copy" && g.has("Copy"));
    CHECK_EQ(g.press("Close"), "closed");
    CHECK(g.island.shown() == Show::nothing && !g.has("Close"));
}

TEST("the island comes as a drop and goes as a drop") {
    Glass g;
    g.island.show({ .show = Show::recording });
    g.stage.advance(1 / 60.);
    CHECK(g.width() < 90 && g.island.shape().alpha < 0.4f);
    g.stage.advance(1 / 60.);
    g.stage.click(g.stage.find("Finish")->rect.center());  // Too early: the user cannot see it.
    CHECK(g.take().empty());
    float most = 0;
    for (int i = 0; i < 60; ++i) g.stage.advance(1 / 60.), most = std::max(most, g.width());
    CHECK(most > 228 && most < 234 && g.width() == 228 && g.island.shape().alpha == 1);

    g.stage.press("Discard Recording"), g.stage.advance(1), g.island.show({ .show = Show::error, .text = "Error" }), g.stage.advance(1);
    g.stage.press("Close"), g.stage.advance(0.05);
    CHECK_EQ(g.take(), "closed");
    CHECK(g.island.shown() == Show::nothing && g.island.shape().alpha == 1 && g.island.shape().rect.h < 44);  // First it becomes small, and then it fades.
    const ui::Rect small = g.island.shape().rect;
    g.stage.advance(0.1);
    const float alpha = g.island.shape().alpha;
    CHECK(alpha < 0.8f && alpha > 0.1f && g.width() < small.w);
    g.island.show({ .show = Show::recording }), g.stage.advance(1 / 60.);  // The next capture starts now: the same glass comes back.
    CHECK(g.island.shape().alpha > alpha - 0.1f && g.width() < 200 && g.island.shown() == Show::recording);
    g.stage.advance(1);
    CHECK(g.width() == 228 && g.island.shape().alpha == 1 && g.press("Finish") == "stop");
}
TEST("one state of the island dissolves into the next one") {
    Glass g;
    int   ms         = 83'000;
    g.island.elapsed = [&] { return ms; };
    g.show({ .show = Show::recording });
    const ui::Point finish = g.stage.find("Finish")->rect.center();
    ms                     = 99'000;
    g.island.show(kAsk);
    float last = g.width(), most = 0;
    g.stage.advance(1 / 60.);
    CHECK(g.width() - last < 40 && g.has("Finish") && g.stage.find("Recording")->value == "1:23");  // The old state does not change anymore.
    g.stage.click(finish);
    CHECK(g.take().empty());
    for (int i = 0; i < 60; ++i) {
        g.stage.advance(1 / 60.);
        const ui::Rect now = g.island.shape().rect;
        CHECK(now.center().x == 324 && now.y == 34 && now.h == 44 && std::abs(now.w - last) < 60);  // No jump.
        last = now.w, most = std::max(most, now.w);
    }
    CHECK(most > 557 && most < 570 && last == 556 && !g.has("Finish"));
}
TEST("a part of the island comes and goes at its place") {
    Glass g;
    g.show({ .show = Show::recording });
    const auto     end    = [&] { return g.island.shape().rect.right(); };
    const ui::Rect finish = g.stage.find("Finish")->rect;
    g.stage.press("Discard Recording"), g.stage.advance(1 / 60.);
    g.stage.click(finish.center());  // The button goes, so a click has no effect. The next buttons are not there yet.
    CHECK(g.take().empty() && g.has("Finish") && std::abs(g.stage.find("Finish")->rect.x - finish.x) < 1);
    for (int i = 0; i < 40; ++i) {
        g.stage.advance(1 / 60.);
        if (const auto * keep = g.stage.find("Keep")) CHECK(std::abs(keep->rect.right() - 16 - end()) < 2);  // It hangs on the right wall.
    }
    CHECK(g.width() == 258 && !g.has("Finish"));

    // The editor opens like a drawer: the glass goes down, and the sheet is never longer than the glass.
    g.show({ .show = Show::sent, .text = "Sent to Fix the layout", .rule = rule_of(false) });
    g.stage.press("Always…");
    float tall = 44, most = 0;
    for (int i = 0; i < 60; ++i) {
        g.stage.advance(1 / 60.);
        tall = g.island.shape().rect.h, most = std::max(most, tall);
        if (i == 2) CHECK(tall > 60 && tall < 250);
    }
    CHECK(tall == 383 && most > 384 && most < 395 && g.width() == 320);
    g.stage.press("Cancel"), g.stage.advance(0.05);
    CHECK(g.island.shape().rect.h > 44 && g.island.shape().rect.h < 383 && g.press("Save rule").empty());
    g.stage.advance(1);
    CHECK(g.island.shape().rect.h == 44 && !g.has("Save rule"));
}
TEST("the light of the island tells that it works, and the island stays on the screen") {
    Glass g;
    g.island.place({ .frame = { 0, 0, 500, 300 }, .visible = { 0, 24, 500, 276 }, .id = 7 });
    g.show({ .show = Show::processing, .text = "Processing…" });
    CHECK(run_until([&] { return g.stage.advance(0.1), g.width() == 128; }, 20));  // Without a spinner when the light is ready.
    g.show(kAsk);
    CHECK_EQ(g.width(), 476);
    CHECK(g.has("Close") && g.has("Send"));
    g.show({ .show = Show::sending, .text = std::string(200, 'x') });
    CHECK_EQ(g.width(), 476);
    CHECK_EQ(NSStatusWindowLevel + ui::kAboveMenus, NSScreenSaverWindowLevel);
}

TEST("the island goes away after some seconds") {
    // The state is there until just before the last number, and the pointer on the glass stops the clock.
    const auto lives = [](Island::State state, double seconds) {
        Glass g;
        g.show(state);
        g.stage.pointer({ 324, 60 }), g.stage.advance(seconds);  // The pointer comes and stays.
        CHECK(g.island.shown() == state.show && g.did.empty());
        g.stage.pointer({ 10, 500 }), g.stage.advance(seconds - 0.2);
        CHECK(g.island.shown() == state.show && g.did.empty());
        g.stage.advance(0.4);
        CHECK(g.island.shown() == Show::nothing);
        CHECK_EQ(g.take(), "closed");
    };
    lives({ .show = Show::error, .text = "Error" }, 6.5);
    lives({ .show = Show::sent, .text = "Sent to Docs", .rule = rule_of(false) }, 4);
    lives({ .show = Show::saved, .text = "Saved", .detail = "OpenCode offline" }, 25);
    lives({ .show = Show::processing, .text = "Processing…" }, 45);

    Glass g;  // A capture takes as long as the user wants. A step in the same state starts the clock again.
    g.show({ .show = Show::recording }), g.stage.advance(50);
    CHECK(g.island.shown() == Show::recording);
    g.show({ .show = Show::sending, .text = "Sending to Docs…" }), g.stage.advance(40);
    g.show({ .show = Show::sending, .text = "Sending to Docs…" }), g.stage.advance(40);
    CHECK(g.island.shown() == Show::sending && g.did.empty());
}
TEST("the user has some seconds for an undo") {
    const Island::State sent{ .show = Show::sent, .text = "Sent to Docs", .undo = 3s, .rule = rule_of(false) };
    Glass               g;
    g.show(sent), g.stage.advance(1);
    CHECK_EQ(g.press("Undo"), "undo");
    g.stage.pointer({ 324, 60 }), g.stage.advance(20);  // The pointer gives 25 seconds more.
    CHECK(g.has("Undo"));
    g.stage.advance(6), g.stage.pointer({ 10, 500 }), g.stage.advance(3);
    CHECK(!g.has("Undo") && g.has("Always…"));
    g.island.show(sent), g.stage.advance(1);  // A saved rule does not bring the ring back.
    CHECK(!g.has("Undo"));

    Glass plain;
    plain.show({ .show = Show::sent, .text = "Sent to Docs", .undo = 1s });
    plain.stage.advance(1);
    CHECK(!plain.has("Undo") && plain.did.empty());
    plain.stage.advance(1.5);
    CHECK_EQ(plain.take(), "closed");
}
TEST("the list finds a session with the keyboard and the pointer") {
    Glass g;
    g.show(kAsk);
    CHECK(g.press("Choose Session").empty() && g.has("Search sessions…") && g.has("s3") && g.has("Seven") && !g.has("Eight"));  // A session without a title shows its id.
    CHECK_EQ(g.stage.find(kOpen[0].title)->rect.h, 36);
    g.stage.advance(60);  // An open list stays.
    CHECK_EQ(g.key(key::enter), "send s1");
    CHECK(g.key(key::down).empty() && g.key(key::enter) == "send s2");
    g.key(key::up), g.key(key::up);  // The selection goes around, and the list follows it.
    CHECK(g.has("Nine") && !g.has("Work") && g.key(key::enter, mod::left_shift) == "send s9 always");

    g.stage.type("DEV rule"), g.stage.advance(0.5);  // Each word is in the title, the folder, the id, or the reason.
    CHECK(g.has(kOpen[0].title) && !g.has("Work"));
    g.stage.type("docs"), g.stage.advance(0.5);
    CHECK_EQ(g.key(key::enter), "send s4");
    g.stage.type("nobody"), g.stage.advance(0.5);
    CHECK(g.key(key::enter).empty() && !g.has("Docs"));
    g.stage.type(""), g.stage.advance(0.5);

    const auto row = [&](std::string_view label) { return g.stage.find(label)->rect.center(); };
    g.stage.pointer(row("Docs")), g.stage.advance(0.5);
    CHECK_EQ(g.key(key::enter), "send s4");
    g.stage.send({ .kind = ui::Event::Kind::scroll, .at = row("Docs"), .scroll = { 0, -80 } }), g.stage.advance(0.5);
    CHECK(g.has("Nine") && !g.has("Work"));
    g.stage.click(row("Eight"));
    CHECK_EQ(g.take(), "send s8");
    CHECK(g.press("Always send").empty() && g.stage.find("Always send")->value == "1");
    g.stage.click(row("Eight"));
    CHECK_EQ(g.take(), "send s8 always");
    CHECK_EQ(g.press("Send"), "send s1 always");
    CHECK(g.key(key::escape).empty() && !g.has("Search sessions…") && g.press("Send") == "send s1");
    g.press("Choose Session");
    CHECK(g.has("Work") && g.stage.find("Always send")->value == "0");  // A new list starts at the top.

    g.island.show({ .show = Show::saved, .text = std::string(kSaid), .detail = "No open sessions" }), g.stage.advance(0.5);
    CHECK(!g.has("Search sessions…") && !g.has("Send"));
}
TEST("the editor saves, changes, and removes a rule") {
    const auto open = [](bool saved) {
        auto g = std::make_unique<Glass>();
        g->show({ .show = Show::sent, .text = "Sent to Fix the layout", .rule = rule_of(saved) });
        g->press("Always…");
        return g;
    };
    auto g = open(false);
    CHECK(g->has("Save rule") && g->has("Cancel") && g->has("Finder"));
    CHECK(g->press("Cancel").empty() && !g->has("Save rule"));
    g->press("Always…");
    CHECK(g->press("Finder").empty() && g->press("web-app").empty());
    CHECK(g->press("Save rule") == "remember 2 1" && !g->has("Save rule"));
    g->press("Always…");  // A new editor starts from the rule.
    CHECK_EQ(g->key(key::enter), "remember 0 0");
    g->press("Always…"), g->key(key::down);
    CHECK_EQ(g->key(key::enter), "remember 1 0");
    g->press("Always…"), g->key(key::up);
    CHECK_EQ(g->key(key::enter), "remember 2 0");

    g = open(true);
    CHECK(g->has("Remove rule") && g->press("Done").empty() && !g->has("Done"));
    g->press("Always…"), g->press("web-app");
    CHECK(g->has("Update rule") && !g->has("Done") && g->press("Update rule") == "remember 0 1");
    g->press("Always…");
    CHECK(g->key(key::escape).empty() && !g->has("Remove rule"));
    g->press("Always…");
    CHECK_EQ(g->press("Remove rule"), "forget");
    g->press("Always…"), g->stage.advance(30);
    CHECK(g->has("Remove rule") && g->did.empty());
}

// --- The delivery -----------------------------------------------------------------------------------------------------

namespace {
constexpr std::string_view kSessions =
    R"({"data":[{"id":"ses_1","title":"Docs","directory":"/work/docs","time":{"updated":10}},{"id":"ses_2","title":"","directory":"/work/web","time":{"updated":20,"busy":5}}]})";

// A saved annotation, a fake OpenCode, and the island between them.
struct Post {
    TempFolder               temp;
    FakeOpenCode             server;
    int64_t                  now = 1'000'000;
    Router                   router{ { .folder = [this] { return temp / "annotation-router"; },
                                       .read =
                                           [](const std::string & d) -> Result<router::Parcel> {
                                               return router::Parcel{ .dir = d, .id = "cap-1", .summary = "Fix the header", .sheet_name = {}, .sheet = {} };
                                           },
                                       .server = [this] { return server.endpoint(); },
                                       .now    = [this] { return now; },
                                       .home   = "/Users/example" } };
    Glass                    glass;
    Delivery                 delivery{ router, glass.island };
    std::vector<std::string> notes;
    Subscription             link = delivery.note.connect([this](const std::string & text) { notes.push_back(text); });

    Post() {
        CHECK(make_folders(temp / "a.hexannotation").has_value());
        server.answers["GET /api/session"]                = { 200, std::string(kSessions) };
        server.answers["POST /api/session/ses_1/prompt"]  = { 200, R"({"data":{"id":"msg_1"}})" };
        delivery.copy   = [this](const std::string & text) { glass.did.push_back("copy " + text); };
        delivery.reveal = [this](const std::string & path) { glass.did.push_back("reveal " + file_name(path)); };
    }
    void offer(router::Context context = { .app = "Safari", .bundle_id = "com.apple.Safari", .url = "https://example.com" }, std::string picture = {}) {
        delivery.offer({ .dir = temp / "a.hexannotation", .text = "Move this", .picture = std::move(picture), .summary = "The summary", .context = std::move(context), .apps = { "Notes" } });
    }
    // Waits until the island shows this text, or this control.
    bool shows(std::string_view label, std::string_view detail = {}) {
        return run_until([&] {
            glass.stage.send({}), glass.stage.advance(0.5);
            const auto * n = glass.stage.find(label);
            return n && (detail.empty() || n->value == detail);
        });
    }
    std::string rules() {
        std::string out;
        auto        c = router.state().config();
        for (const auto scope : { router::Scope::site, router::Scope::folder, router::Scope::app })
            for (const auto & r : c.rules(scope)) out += std::format("{}>{} ", r.pattern, r.session);
        return out;
    }
};
}  // namespace

TEST("the user sends an annotation and takes it back") {
    Post p;
    p.offer({ .app = "Safari", .bundle_id = "com.apple.Safari", .url = "https://example.com" }, "/none/sheet.png");
    CHECK(p.shows("Move this", "Checking OpenCode…"));
    CHECK(p.shows("Send"));  // The newest session has no title, so its id is the title.
    CHECK(p.glass.press("Copy") == "copy The summary" && p.notes == std::vector<std::string>{ "Copied annotation summary" });
    p.glass.press("Choose Session");
    CHECK(p.glass.has("ses_2") && p.glass.has("Docs") && p.glass.has("Always send"));
    p.glass.press("Docs");
    CHECK(p.shows("Sent to Docs") && p.glass.has("Undo") && p.glass.has("Always…") && p.rules().empty());
    CHECK_EQ(p.server.requests.back().line, "POST /api/session/ses_1/prompt");
    CHECK(p.server.requests.back().body.contains("Fix the header") && p.notes.back().starts_with("delivered cap-1 -> ses_1"));

    // An undo opens the list again, now with the last choice.
    for (const auto * step : { "interrupt", "revert/stage", "revert/commit" }) p.server.answers[std::format("POST /api/session/ses_1/{}", step)] = { 200, "{}" };
    p.now += 5'000;
    p.glass.press("Undo");
    CHECK(p.shows("Send") && p.notes.back() == "Taken back");
    CHECK_EQ(p.glass.press("Send"), "");
    CHECK(p.shows("Sent to Docs"));

    p.server.answers["POST /api/session/ses_1/revert/stage"] = { 409, "{}" };
    p.glass.press("Undo");
    CHECK(p.shows("Couldn't revert — already started in Docs") && p.glass.island.shown() == Show::error);
    p.server.answers["POST /api/session/ses_1/prompt"] = { 200, "{}" };  // Without the id of the message, only the session stops.
    p.offer(), CHECK(p.shows("Send"));
    p.glass.press("Send"), CHECK(p.shows("Undo"));
    p.glass.press("Undo");
    CHECK(p.shows("Interrupted Docs (message kept)") && p.glass.island.shown() == Show::sent && !p.glass.has("Undo"));

    p.server.answers["POST /api/session/ses_1/prompt"] = { 500, "{}" };
    p.offer(), CHECK(p.shows("Send"));
    p.glass.press("Send");
    CHECK(p.shows("delivery failed (HTTP 500); queued for retry") && p.glass.island.shown() == Show::error && p.notes.back() == "delivery failed (HTTP 500); queued for retry");
}
TEST("a rule sends an annotation without a question") {
    Post p;
    p.offer(), CHECK(p.shows("Send"));
    p.glass.press("Choose Session"), p.glass.press("Always send"), p.glass.press("Docs");
    CHECK(p.shows("Sent to Docs") && p.rules() == "example.com>ses_1 " && p.notes.back().ends_with(" · remembered rule"));
    CHECK_EQ(p.glass.stage.find("Always…")->rect.w, 93);  // With a check.
    p.offer(), CHECK(p.shows("Sent to Docs"));
    p.glass.press("Always…");
    CHECK(p.glass.has("Done") && p.glass.has("Notes") && p.glass.has("docs"));

    // Another choice in the editor replaces the rule.
    p.glass.press("Safari"), p.glass.press("docs"), p.glass.press("Update rule");
    CHECK(p.rules() == "com.apple.Safari>/work/docs " && p.notes.back() == "Always sending Safari to docs");
    p.glass.press("Always…"), p.glass.press("Remove rule");
    CHECK(p.rules().empty() && p.notes.back() == "Removed routing rule for Safari");
    CHECK_EQ(p.glass.stage.find("Always…")->rect.w, 89);
    p.glass.press("Always…");
    CHECK(p.glass.has("Save rule"));
    p.glass.press("Save rule");
    CHECK(p.rules() == "example.com>ses_1 " && p.notes.back() == "Always sending example.com to Docs");

    p.router.set_automatic(false);  // Now the user decides, without a suggestion.
    p.offer(), CHECK(p.shows("Send"));
    p.glass.press("Choose Session");
    CHECK(p.glass.has("ses_2") && !p.glass.has("Sent to Docs"));

    p.router.set_automatic(true);  // After an undo, the rule does not send it again.
    p.server.answers["POST /api/session/ses_1/interrupt"] = { 404, "{}" };
    p.offer(), CHECK(p.shows("Undo"));
    p.glass.press("Undo");
    CHECK(p.shows("Send") && p.notes.back() == "Taken back");
}
TEST("an annotation without OpenCode") {
    Post p;
    const auto info = std::exchange(p.server.answers["GET /api/info"], { 500, "" });
    p.offer();
    CHECK(p.shows("Move this", "OpenCode offline") && p.glass.has("Copy"));
    p.server.answers["GET /api/info"]    = info;
    p.server.answers["GET /api/session"] = { 200, R"({"data":[]})" };
    p.offer();
    CHECK(p.shows("Move this", "No open sessions") && !p.glass.has("Send"));

    // Another capture starts, or the user closes the island: a late answer has no effect.
    p.server.answers["GET /api/session"] = { 200, std::string(kSessions) };
    p.offer(), p.delivery.drop();
    p.glass.island.show({ .show = Show::recording });
    CHECK(run_until([&] { return p.server.requests.size() >= 5; }) && !run_until([&] { return p.glass.island.shown() != Show::recording; }, 0.1));
    p.offer(), p.glass.stage.advance(1), p.glass.press("Close");
    CHECK(run_until([&] { return p.server.requests.size() >= 7; }) && !run_until([&] { return p.glass.island.shown() != Show::nothing; }, 0.1));

    const std::string picture = p.temp / "sheet.png";
    CHECK(ui::Stage([](ui::Ui &) {}, { 10, 10 }, ui::make_theme(true)).save_png(picture).has_value());
    p.offer({}, picture), CHECK(p.shows("Open Contact Sheet"));
    CHECK_EQ(p.glass.press("Open Contact Sheet"), "reveal sheet.png");
}

// --- The session ------------------------------------------------------------------------------------------------------

namespace {
using Phase = Annotate::Phase;

// A speech engine that hears "Move this" in each piece of audio. While `slow_model` is on, it needs forever.
std::atomic<bool> slow_model = false;
struct FakeModel final : Recognizer {
    SpeechInfo         about;
    const SpeechInfo & info() const override { return about; }
    Result<cex::Transcript> run(std::span<const float>, const SpeechOptions &, std::stop_token stop) override {
        while (slow_model && !stop.stop_requested()) std::this_thread::sleep_for(1ms);
        if (stop.stop_requested()) return std::unexpected(kCancelled);
        return cex::Transcript{ .text = "Move this", .words = { { 100, 300, "Move" }, { 350, 700, "this" } } };
    }
    Result<>                           begin(const SpeechOptions &) override { return fail("no live text"); }
    Result<std::optional<std::string>> feed(std::span<const float>, std::stop_token) override { return std::nullopt; }
    Result<cex::Transcript>            finish(std::stop_token) override { return cex::Transcript(); }
    void                               reset() override {}
};
Result<const EngineLibrary *> fake_library() {
    static constexpr EngineLibrary kLibrary{ .open = [](const LoadOptions &) -> Result<std::unique_ptr<Recognizer>> { return std::make_unique<FakeModel>(); }, .transcribe_file = nullptr };
    return &kLibrary;
}

// A display. Its frames come from the test.
struct FakeDisplay final : rec::Stream {
    struct Wire {
        std::string                             error;   // Why there is no recording.
        RecordingTarget                         target;
        RecordingOptions                        options;
        Fn<void(rec::Track, CMSampleBufferRef)> sample;  // Empty until the recording runs.
        Fn<void(Error)>                         stopped;
    };
    explicit FakeDisplay(std::shared_ptr<Wire> w) : wire(std::move(w)) {}
    Task<Result<Source>> find(const RecordingTarget & target, const RecordingOptions & options) override {
        wire->target = target, wire->options = options, wire->sample = nullptr;
        co_await sleep(1ms);
        if (!wire->error.empty()) co_return fail("{}", wire->error);
        co_return Source{ { 0, 0, 500, 250 }, { 320, 160 }, false };
    }
    Task<Result<>> start(const RecordingOptions &, rec::Pixels, Fn<void(rec::Track, CMSampleBufferRef)> sample, Fn<void(Error)> stopped) override {
        wire->sample = std::move(sample), wire->stopped = std::move(stopped);
        co_return Result<>();
    }
    void                  show_windows() override {}
    void                  stop() override {}
    std::shared_ptr<Wire> wire;
};

// The session with a fake screen, microphone, model, and OpenCode. The clock moves only when the test says so.
struct Studio {
    TempFolder                              temp;
    FakeOpenCode                            server;
    std::shared_ptr<FakeDisplay::Wire>      display = std::make_shared<FakeDisplay::Wire>();
    FakeElement                             page;
    SettingsStore                           settings{ temp / "settings.json" };
    Speech                                  speech{ fake_library };
    Router                                  router{ { .folder = [this] { return temp / "annotation-router"; }, .read = read_parcel,
                                                     .server = [this] { return server.endpoint(); }, .home = "/Users/example" } };
    Screen                                  screen{ [this](auto, auto) { return std::make_unique<FakeElement>(page); } };
    Clock::time_point                       begin{ 1000s }, now = begin;
    rec::Nanos                              first{};  // The start of the capture on the clock of the frames.
    std::function<void(const AudioBlock &)> voice;    // Empty while the microphone is closed.
    Fn<bool(const ui::Event &)>             user;     // Gets what the user does. Empty while nobody looks.
    bool                                    allowed = true, busy = false;
    std::vector<std::string>                did, saved;
    std::string                             clipboard, folder = temp / "annotations";
    std::optional<Annotate>                 annotate;
    std::array<Subscription, 3>             links;
    ui::Stage                               stage{ [this](ui::Ui & ui) { annotate ? annotate->island().draw(ui) : void(); }, { 648, 520 }, ui::make_theme(true), 1 };

    Studio() {
        slow_model = false;
        speech.load({ .path = "fake" });
        CHECK(run_until([&] { return speech.state() == Speech::State::ready; }));
        annotate.emplace(Annotate::Parts{ .settings = settings, .speech = speech, .router = router, .screen = screen,
                                          .folder        = [this] { return folder; },
                                          .listen        = [this](auto f) { return voice = std::move(f), std::shared_ptr<void>(nullptr, [this](void *) { voice = nullptr; }); },
                                          .use_model     = [] { return nullptr; },
                                          .options       = [] { return SpeechOptions{ .language = "en" }; },
                                          .allowed       = [this] { return allowed; },
                                          .ask           = [this] { did.push_back("ask"); },
                                          .other_capture = [this] { return busy; } },
                         AnnotateSystem{ .windows  = false,
                                         .recorder = { [this] { return std::make_unique<FakeDisplay>(display); }, [](bool, bool, auto) { return Subscription(); } },
                                         .user     = [this](auto f) { return user = std::move(f), Subscription(std::shared_ptr<void>(nullptr, [this](void *) { user = nullptr; })); },
                                         .screen   = [] { return ui::Screen{ .frame = { 2000, 100, 1000, 500 }, .visible = { 2000, 124, 1000, 476 }, .id = 5 }; },
                                         .app      = [] { return AppInfo{ "Safari", "com.apple.Safari", 7 }; },
                                         .others   = [] { return std::vector<router::WindowInfo>(); },
                                         .clock    = [this] { return now; },
                                         .copy     = [this](const std::string & text) { clipboard = text, did.push_back("copy"); },
                                         .reveal   = [](const std::string &) {} });
        links = { annotate->changed.connect([this] { did.push_back(std::format("{}{}", name_of(annotate->phase()), annotate->phase() == Phase::idle && annotate->busy() ? " (busy)" : "")); }),
                  annotate->saved.connect([this](const std::string & dir) { saved.push_back(dir), did.push_back("saved"); }),
                  annotate->note.connect([this](const std::string & text) { did.push_back("note: " + text); }) };
    }
    std::string took() { return join(std::exchange(did, {}), ", "); }
    void        at(int64_t ms) { now = begin + std::chrono::milliseconds(ms); }
    bool        wait(Phase phase) { return run_until([&] { return annotate->phase() == phase; }, 10); }
    // Starts a capture, and waits for the recorder.
    bool start() {
        begin = now += 1s, first = rec::host_now(), display->sample = nullptr;
        return annotate->start() && run_until([&] { return bool(display->sample); });
    }
    // The screen from one time of the capture to another one.
    void show(int64_t from, int64_t to) {
        for (; from < to; from += 100) display->sample(rec::Track::video, screen_frame({ 320, 160 }, from, first + std::chrono::milliseconds(from)).get()), run_until([] { return false; }, 0.003);
    }
    void speak(int64_t from, int64_t to) {
        std::vector<float> tone(ms_to_samples(20));
        for (size_t i = 0; i < tone.size(); ++i) tone[i] = 0.3f * std::sin(float(i) * 0.2f);
        for (; from < to; from += 20) at(from + 20), voice(AudioBlock{ .pcm = tone, .peak = 0.3f, .rms = 0.2f });
    }
    // The user does something at a point of the screen, at this time of the capture. Returns true if no other app gets it.
    bool act(ui::Event::Kind kind, ui::Point p, int64_t ms, KeyCode key = 0) { return at(ms), user({ .kind = kind, .at = { 2000 + p.x, 100 + p.y }, .key = key }); }
    bool pen_is_on() { return shows("Draw") && stage.find("Draw")->value == "1"; }
    std::vector<FileInfo> folders() const { return list_folder(folder); }
    // Waits until the island shows this text or this control.
    bool shows(std::string_view label) {
        return run_until([&] { return stage.send({}), stage.advance(0.5), stage.find(label) != nullptr; });
    }
};
}  // namespace

TEST("a capture becomes a package, and a rule sends it") {
    Studio s;
    Annotate & a = *s.annotate;
    s.page.texts = { { "AXRole", u"AXWebArea" }, { "AXURL", u"https://me@example.com/docs?token=1" } };
    FakeElement window;
    window.texts    = { { "AXRole", u"AXWindow" }, { "AXTitle", u"Example Docs" } };
    s.page.elements = { { "AXParent", std::make_shared<FakeElement>(window) }, { "AXWindow", std::make_shared<FakeElement>(window) } };
    s.server.answers["GET /api/session"]               = { 200, std::string(kSessions) };
    s.server.answers["POST /api/session/ses_1/prompt"] = { 200, R"({"data":{"id":"msg_1"}})" };
    CHECK(s.router.change([](router::Config & c) { c.sites = { { .pattern = "example.com", .session = "ses_1", .title = {}, .server = {} } }; }));
    CHECK(s.settings.update([](Settings & v) { v.capture_frame_rate = 30, v.capture_max_resolution = 1080, v.capture_record_mic = false; }).has_value());

    CHECK(s.start() && a.phase() == Phase::recording && a.busy() && s.shows("Finish"));
    CHECK(s.display->target.display == 5 && s.display->options.frame_rate == 30 && s.display->options.max_height == 1080 && !s.display->options.microphone && !s.display->options.clicks);
    s.show(200, 3000), s.speak(400, 1600);
    using Kind = ui::Event::Kind;
    CHECK(s.stage.press("Draw") && s.pen_is_on() && !s.act(Kind::down, { 100, 250 }, 600) && !s.act(Kind::move, { 500, 250 }, 800) && !s.act(Kind::up, { 500, 250 }, 800));
    CHECK(s.act(Kind::key, {}, 900, key::escape) && !s.pen_is_on() && !s.act(Kind::key, {}, 950, key::escape));  // Without the pen, Escape is for the other app.
    CHECK(!s.act(Kind::down, { 900, 100 }, 2500) && !s.act(Kind::up, { 900, 100 }, 2500));
    s.at(3000);
    CHECK(a.elapsed() == 3000 && a.status().starts_with("phase=recording id=") && a.toggle() && !s.user && !s.voice);
    CHECK(s.shows("Sent to Docs"));
    const std::string dir = s.saved.at(0);
    const Annotation  p   = read_folder(dir).value().annotation;
    CHECK_EQ(s.took(), std::format("recording, finalizing, transcribing, saving, idle, copy, saved, note: delivered {} -> ses_1", p.id));
    CHECK(!a.busy() && a.status() == std::format("phase=idle id= last={} err=", dir) && dir == s.folder + "/" + s.folders()[0].name);
    CHECK_EQ(join(list_folder(dir) | std::views::transform(&FileInfo::name), " "), "annotation.json audio.wav contact-sheet.png frames recording.mp4 summary.md");
    CHECK(s.clipboard == read_file(dir + "/summary.md").value() && s.clipboard.contains("Move this") && s.server.requests.back().body.contains("contact-sheet.png"));

    CHECK(dir.ends_with(p.id + ".hexannotation") && p.duration_ms == 3000 && p.created_at_ms > 1'700'000'000'000 && p.audio_stopped_at_ms == 0 && p.video_offset_ms > 100 && p.video_offset_ms <= 200);
    CHECK(p.target.mode == "screen" && p.target.app == "Safari" && p.target.bundle_id == "com.apple.Safari" && p.target.title == "Example Docs" &&
          p.target.url == "https://example.com/docs" && p.target.frame.width == 1000);
    CHECK(p.transcript && p.transcript->text == "Move this" && p.transcript->words.at(0).t0 == 500 && p.transcript->words.at(1).t1 == 1100);
    CHECK(p.strokes.size() == 1 && p.marks.size() == 1 && p.marks[0].shape == "line" && p.events.size() == 1 && p.events[0].x == 9000 && times(p) == std::vector<int64_t>{ 800, 2500 });
    const auto color = [&](size_t i) { return Colors(ui::Image::load(std::format("{}/{}", dir, p.keyframes.at(i).file))).at(0.02, 0.02); };
    CHECK(red(color(0)) && blue(color(1)));  // The movie starts 200 ms after the capture, and the pictures have the right time.
}
TEST("a capture starts only at the right moment") {
    Studio s;
    Annotate & a = *s.annotate;
    CHECK(s.settings.update([](Settings & v) { v.capture_enabled = false; }) && !a.start());
    CHECK(s.settings.update([](Settings & v) { v.capture_enabled = true; }).has_value());
    s.busy = true;
    CHECK(!a.toggle() && s.took().empty());
    s.busy = false, s.allowed = false;
    CHECK(!a.start() && a.island().shown() == Show::error && s.folders().empty());
    CHECK_EQ(s.took(), "ask, note: Grant Screen Recording in System Settings to annotate.");
    CHECK_EQ(a.status(), "phase=idle id= last= err=Grant Screen Recording in System Settings to annotate.");
    s.allowed = true, s.folder = s.temp / "settings.json";  // A file is in the way.
    CHECK(!a.start() && s.took() == "note: Could not create annotation bundle directory.");
    CHECK(!a.finish() && !a.cancel() && !a.busy() && s.took().empty());

    s.folder = s.temp / "annotations";
    CHECK(s.start() && !a.start());
    s.show(0, 500), s.at(500);
    CHECK(a.finish() && !a.finish() && !a.start() && s.wait(Phase::idle));
    s.at(899);
    CHECK(!a.start());  // The same press of a key must not start another capture.
    s.at(900);
    CHECK(a.start() && a.cancel());
}
TEST("a capture without a movie is an error") {
    Studio s;
    Annotate & a = *s.annotate;
    const auto rest = [&] { return run_until([&] { return !a.busy(); }) && s.folders().empty() ? s.took() : "busy"; };
    CHECK(a.start() && a.finish());  // Before the first frame.
    CHECK_EQ(rest(), "recording, finalizing, idle (busy), note: Annotation recording produced no video., idle");
    CHECK(s.start() && a.finish());
    CHECK_EQ(rest(), "recording, finalizing, idle (busy), note: No video frames were captured, idle");
    CHECK(s.start());
    s.display->stopped(Error{ "The display is gone" });
    CHECK(s.wait(Phase::idle) && !s.voice && a.island().shown() == Show::error);
    CHECK_EQ(rest(), "recording, idle (busy), note: The display is gone, idle");
    s.display->error = "No display", s.now += 1s;
    CHECK(a.start() && s.wait(Phase::idle));
    CHECK_EQ(rest(), "recording, idle (busy), note: No display, idle");
    CHECK(s.shows("No display") && a.status().ends_with("err=No display"));
}
TEST("a recording that ends too early keeps its work") {
    Studio s;
    CHECK(s.start());
    s.show(0, 800), s.at(1000);
    s.display->stopped(Error{ "The display is gone" });
    CHECK(run_until([&] { return !s.saved.empty(); }, 10));
    CHECK_EQ(s.took(), "recording, finalizing, saving, idle, copy, saved");  // Nobody spoke.
    const Annotation p = read_folder(s.saved.at(0)).value().annotation;
    CHECK(p.duration_ms == 1000 && !p.transcript && p.audio.empty() && p.keyframes.size() == 1 && p.contact_sheet == kContactSheet && s.shows("Saved") && s.shows("Copy"));
}
TEST("the user can discard a capture in each phase, and the app can end") {
    for (const Phase phase : { Phase::recording, Phase::finalizing, Phase::transcribing, Phase::saving }) {
        for (const bool app_ends : { false, true }) {
            Studio s;
            slow_model = phase == Phase::transcribing;
            CHECK(s.start());
            s.show(0, 600), s.speak(0, 600), s.at(600);
            CHECK((phase == Phase::recording || s.annotate->finish()) && s.wait(phase) && s.folders().size() == 1);
            s.took();
            if (app_ends) s.annotate.reset();
            else {
                CHECK(s.annotate->cancel() && !s.annotate->cancel() && s.annotate->phase() == Phase::idle && s.annotate->island().shown() == Show::nothing);
                CHECK(run_until([&] { return !s.annotate->busy(); }) && s.took() == "idle (busy), idle");
            }
            CHECK(run_until([&] { return s.folders().empty(); }, 2) && !s.voice && !s.user && s.clipboard.empty() && s.saved.empty());
            run_until([] { return false; }, 0.6);  // Nothing comes back.
            CHECK(s.folders().empty());
        }
    }
}
TEST("a tap on the shortcut ends a capture, and a hold draws") {
    Studio s;
    Annotate & a = *s.annotate;
    a.key(true), a.key(false);
    CHECK(a.phase() == Phase::recording && run_until([&] { return bool(s.display->sample); }));
    s.first = rec::host_now(), s.show(0, 300);
    a.key(true);
    CHECK(!s.pen_is_on() && run_until([&] { return s.pen_is_on(); }, 1));
    s.act(ui::Event::Kind::move, { 100, 100 }, 100), s.act(ui::Event::Kind::move, { 300, 100 }, 200);
    a.key(false);
    CHECK(a.phase() == Phase::recording && !s.pen_is_on());
    a.key(true), a.key(false);
    CHECK(a.phase() == Phase::finalizing);
    a.key(true), a.key(false);
    CHECK(s.wait(Phase::idle) && !run_until([&] { return a.phase() != Phase::idle; }, 0.3) && s.saved.size() == 1);
    CHECK(read_folder(s.saved[0]).value().annotation.strokes.size() == 1);
}
TEST("the buttons of the island control the capture") {
    Studio s;
    Annotate & a = *s.annotate;
    CHECK(s.start() && s.shows("Draw") && s.stage.press("Draw") && s.pen_is_on() && s.stage.press("Draw") && !s.pen_is_on());
    s.show(0, 300), s.stage.advance(0.5);
    CHECK(s.stage.press("Finish") && a.phase() == Phase::finalizing && s.shows("Processing…") && s.wait(Phase::idle) && s.shows("Copy"));
    CHECK(s.start() && s.shows("Discard Recording") && s.stage.press("Discard Recording") && s.shows("Discard") && s.stage.press("Discard") && a.phase() == Phase::idle);
    CHECK(run_until([&] { return s.folders().size() == 1; }));  // The first capture stays.
}
TEST("the files stay if only the last step fails") {
    Studio s;
    for (const auto & [name, error] : { std::pair{ "summary.md", "Could not write summary.md; recording kept at {}" }, std::pair{ "annotation.json", "Manifest save failed (" } }) {
        CHECK(s.start());
        s.show(0, 300), s.took();
        const std::string dir = s.folder + "/" + s.folders().back().name;
        CHECK(make_folders(std::format("{}/{}/x", dir, name)) && s.annotate->finish() && s.wait(Phase::idle));
        const std::string log = s.took(), text = std::string(error).substr(0, std::string(error).find("{}"));
        CHECK(log.contains("idle, note: " + text) && log.ends_with("recording kept at " + dir) && s.saved.empty() && s.clipboard.empty());
        CHECK(!run_until([&] { return !file_exists(dir + "/recording.mp4"); }, 0.6) && s.annotate->island().shown() == Show::error);
    }
}

// --- The program ------------------------------------------------------------------------------------------------------

TEST("the router gets only files of the package") {
    const TempFolder  dir;
    const std::string folder = dir / "a.hexannotation";
    Package           p{ .annotation = parse(kSample).value().annotation };
    CHECK(publish(folder, p) && write_file(folder + "/contact-sheet.png", "PNG") && write_file(dir / "secret", "secret"));
    router::Parcel parcel = read_parcel(folder).value();
    CHECK(parcel.id == "chart-note" && parcel.dir == real_path(folder) && parcel.sheet == "PNG" && parcel.sheet_name == "contact-sheet.png" && parcel.duration_ms == 3200);
    CHECK_EQ(parcel.summary, summary(p.annotation, parcel.dir));
    CHECK(write_file(folder + "/summary.md", "My text").has_value());
    CHECK_EQ(read_parcel(folder).value().summary, "My text");
    CHECK(remove_file(folder + "/contact-sheet.png") && ::symlink((dir / "secret").c_str(), (folder + "/contact-sheet.png").c_str()) == 0);
    CHECK(read_parcel(folder).value().sheet.empty() && read_parcel(folder).value().sheet_name.empty());
    p.annotation.contact_sheet = "sub/secret";
    CHECK(publish(folder, p) && ::symlink(dir.path.c_str(), (folder + "/sub").c_str()) == 0);
    CHECK(read_parcel(folder).value().sheet.empty());
    CHECK_EQ(read_parcel(dir / "none").error().message, "annotation manifest not found");

    const auto c = context_of({ .app = " Ghostty ", .title = "~/code/app — zsh", .url = " u ", .bundle_id = "" }, "/Users/dev");
    CHECK(c.app == "Ghostty" && c.bundle_id == "Ghostty" && c.cwd == "/Users/dev/code/app" && c.url == "u" && c.window_title == "~/code/app — zsh");
}

TEST("the command line reads and changes packages") {
    const TempFolder dir;
    const auto       run = [&](std::initializer_list<std::string_view> args) {
        const auto r = annotate_command(args, dir / "annotations");
        return std::format("{}{}{}", r.out, r.err, r.code);
    };
    Package p{ .annotation = parse(kSample).value().annotation };
    CHECK(publish(dir / "annotations/x.hexannotation", p).has_value());
    CHECK_EQ(run({}), "chart-note\t0:03\tMove this\n0");
    CHECK_EQ(run({ "validate", "chart" }), "ok chart-note strokes=1 marks=1 keyframes=1 budget=6\n0");
    CHECK_EQ(run({ "show", "latest" }), to_json(Package{ .annotation = p.annotation, .wrapped = false }) + "\n0");
    CHECK(run({ "summary", dir / "annotations/x.hexannotation/" }).starts_with(std::format("[hex-annotate 0:03 · Example · {}]\n", dir / "annotations/x.hexannotation")));
    CHECK_EQ(run({ "show", "nothing" }), "error: annotation manifest not found\n1");
    CHECK_EQ(run({ "show" }), "error: expected annotation id or path\n2");

    const std::string file = dir / "old.json", bad = dir / "bad.json";
    CHECK(write_file(file, kSample).has_value() && write_file(bad, R"({"version":99})").has_value());
    CHECK(run({ "set-dest", file, "ses-42", "Review" }).ends_with("}\n0"));
    const auto d = parse(read_file(file).value()).value().annotation.destination.value();
    CHECK(d.session == "ses-42" && d.title == "Review" && d.via == "cli" && d.sent_at_ms > 0);
    CHECK_EQ(run({ "set-dest", bad, "ses-42" }), "error: invalid annotation JSON\n1");
    CHECK_EQ(read_file(bad).value(), R"({"version":99})");
    CHECK_EQ(run({ "set-dest", file }), "error: expected <manifest.json> <session> [title] [via]\n2");

    const std::pair<std::string_view, std::string_view> clocks[] = { { "1:23", "83000\t1:23" }, { " 0:04.500 ", "4500\t0:04" }, { "90", "90000\t1:30" },
                                                                     { "250ms", "250\t0:00" }, { "1.5s", "1500\t0:01" }, { "60:00", "3600000\t60:00" } };
    for (const auto & [text, out] : clocks) CHECK_EQ(run({ "seek", text }), std::format("{}\n0", out));
    for (const std::string_view wrong : { "nope", "-5", "1:bad", "999999999999999999999:00", "nan", "", "1:-5", "-1:00", "inf" }) CHECK_EQ(run({ "seek", wrong }), "error: invalid clock\n2");
    CHECK_EQ(run({ "seek", "5", "120" }), "4880\t0:04\n0");
    CHECK_EQ(run({ "seek", "5", "+5" }), "4995\t0:04\n0");
    CHECK_EQ(run({ "seek", "100ms", "120" }), "0\t0:00\n0");
    CHECK_EQ(run({ "seek", "500ms", "-250" }), "750\t0:00\n0");

    const std::string receipt = dir / "receipt.json";
    const auto        issued  = annotate_command(std::initializer_list<std::string_view>{ "receipt", "/a/b", "1001", "4242", "gen", "id", "77" }, "");
    CHECK(issued.code == 0 && write_file(receipt, issued.out).has_value());
    CHECK_EQ(run({ "verify-receipt", receipt, "/a/b", "1001", "4242", "id", "77" }), "ok\n0");
    CHECK_EQ(run({ "verify-receipt", receipt, "/a/b", "1001", "4243", "id", "77" }), "mismatch\n1");

    CHECK_EQ(run({ "prune", "--media-days", "0", "--bundle-days", "+0" }), "prune_media=0 expire_dirs=0\n0");
    CHECK_EQ(run({ "prune", "--media-days", "x" }), "error: invalid --media-days\n2");
    p.annotation.created_at_ms = now_ms() - 20 * 86'400'000LL;
    CHECK(publish(dir / "annotations/x.hexannotation", p) && write_file(dir / "annotations/x.hexannotation/recording.mp4", "V") && write_file(dir / "annotations/x.hexannotation/audio.wav", "A"));
    CHECK_EQ(run({ "prune" }), "prune_media=2 expire_dirs=0\n0");
    CHECK_EQ(run({ "prune", "--apply" }), "prune_media=2 expire_dirs=0\n0");
    CHECK_EQ(list_folder(dir / "annotations/x.hexannotation").size(), 1u);
    CHECK_EQ(run({ "prune", "--bundle-days", "5", "--apply" }), "prune_media=0 expire_dirs=1\n0");
    CHECK(list_folder(dir / "annotations").empty());
    CHECK_EQ(run({ "prune", "x" }), "error: unexpected argument 'x'\n2");
    CHECK_EQ(run({ "list", "--what" }), "error: unknown option '--what'\n2");
    CHECK(run({ "what" }).starts_with("usage: cex annotate <list|"));
}

}  // namespace cex
