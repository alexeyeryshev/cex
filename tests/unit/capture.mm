// No test takes a picture of the screen or shows a window: `CaptureSystem` has fakes, each view draws on a `Stage`, and
// the tests of the real windows stop AppKit before it shows them.
#include "capture/editor.hpp"
#include "capture/pane.hpp"
#include "main_window.hpp"

#include "system/clipboard.hpp"

#import <AVFoundation/AVFoundation.h>
#import <AppKit/AppKit.h>
#import <objc/runtime.h>
#include <ranges>
#include <sys/stat.h>
#include <unistd.h>

namespace cex {
using namespace ui;
using namespace std::literals;
using shot::Drawing, shot::Lettering, shot::Mark, shot::Mask, shot::Painter, shot::State, shot::Tool;

namespace {

constexpr uint32_t kRed = 0xff2020, kCyan = 0x10e0ff;
const Theme        kDark = make_theme(true);

// Two colors in squares, so that each change of a pixel shows.
Image checker(int w, int h, uint32_t a = 0x2b303a, uint32_t b = 0x3b4252, int cell = 16) {
    Bitmap m{ w, h, std::vector<uint32_t>(size_t(w) * size_t(h)) };
    for (int i = 0; i < w * h; ++i) m.pixels[size_t(i)] = rgba((i % w / cell + i / w / cell) % 2 ? b : a);
    return m.image();
}
struct Pixels : Bitmap {
    explicit Pixels(const Image & i) : Bitmap(draw(int(i.pixels().w), int(i.pixels().h), [&](Canvas & c) { c.image({ 0, 0, i.pixels().w, i.pixels().h }, i, 0, Fit::stretch); })) {}
    uint32_t operator()(int x, int y) const { return rgba(pixels[size_t(y) * size_t(w) + size_t(x)] & 0xffffff) & 0xffffff; }  // As 0xRRGGBB.
};
size_t changed_pixels(const std::vector<uint32_t> & a, const std::vector<uint32_t> & b) { return size_t(std::ranges::count_if(std::views::zip(a, b), [](const auto & p) { return std::get<0>(p) != std::get<1>(p); })); }
bool   near(float a, float b, float by = 1) { return std::abs(a - b) <= by; }
bool   near(Point a, Point b, float by = 1) { return near(a.x, b.x, by) && near(a.y, b.y, by); }
bool   near(Rect a, Rect b, float by = 1) { return near(Point{ a.x, a.y }, Point{ b.x, b.y }, by) && near(a.w, b.w, by) && near(a.h, b.h, by); }

// What is waiting for the main thread runs.
void settle(double seconds = 0.02) { run_until([] { return false; }, seconds); }

void drag(Stage & s, Point from, Point to, Mods mods = 0) {
    s.send({ .kind = Event::Kind::move, .at = from, .mods = mods });
    s.send({ .kind = Event::Kind::down, .at = from, .clicks = 1, .mods = mods });
    s.send({ .kind = Event::Kind::move, .at = { (from.x + to.x) / 2, (from.y + to.y) / 2 }, .mods = mods });
    s.send({ .kind = Event::Kind::move, .at = to, .mods = mods });
    s.send({ .kind = Event::Kind::up, .at = to, .mods = mods });
}
std::string titles(const std::vector<MenuItem> & menu) {
    std::string out;
    for (const MenuItem & i : menu) out += (out.empty() ? "" : "|") + (i.separator ? "-" : i.title);
    return out;
}
void choose(const std::vector<MenuItem> & menu, std::string_view title) {
    const auto i = std::ranges::find(menu, title, &MenuItem::title);
    if (CHECK(i != menu.end() && i->action)) i->action();
}
NSPasteboard * clipboard_of_test() {
    static const std::string name = std::format("local.cex.test.capture.{}", getpid());
    ::setenv("CEX_CLIPBOARD", name.c_str(), 1);
    return [NSPasteboard pasteboardWithName:@(name.c_str())];
}
// Only the types: macOS writes a message to the log when a test reads the path. The tests of `system` read it.
bool has_file(NSPasteboard * p) { return [p.types containsObject:NSPasteboardTypeFileURL]; }
bool has_picture(NSPasteboard * p) { return [p.types containsObject:NSPasteboardTypePNG]; }
void write_png(const std::string & path, const Image & picture = checker(64, 48)) {
    (void) make_folders(folder_of(path));
    CHECK(write_file(path, encode({ picture, 1 }, ImageFormat::png).value()).has_value());
}
void set_time(const std::string & path, int64_t ms) {
    const timeval t[] = { { ms / 1000, int(ms % 1000) * 1000 }, { ms / 1000, int(ms % 1000) * 1000 } };
    CHECK(::utimes(path.c_str(), t) == 0);
}
void write_movie(const std::string & path, int w, int h, int frames = 6) {
    (void) make_folders(folder_of(path));
    AVAssetWriter * const      writer = [AVAssetWriter assetWriterWithURL:[NSURL fileURLWithPath:@(path.c_str())] fileType:AVFileTypeMPEG4 error:nil];
    AVAssetWriterInput * const input  = [AVAssetWriterInput assetWriterInputWithMediaType:AVMediaTypeVideo
                                                                          outputSettings:@{ AVVideoCodecKey : AVVideoCodecTypeH264, AVVideoWidthKey : @(w), AVVideoHeightKey : @(h) }];
    AVAssetWriterInputPixelBufferAdaptor * const pictures = [AVAssetWriterInputPixelBufferAdaptor assetWriterInputPixelBufferAdaptorWithAssetWriterInput:input sourcePixelBufferAttributes:nil];
    [writer addInput:input];
    [writer startWriting];
    [writer startSessionAtSourceTime:kCMTimeZero];
    for (int i = 0; i < frames; ++i) {
        CVPixelBufferRef frame = nullptr;
        CVPixelBufferCreate(nullptr, size_t(w), size_t(h), kCVPixelFormatType_32BGRA, nullptr, &frame);
        CVPixelBufferLockBaseAddress(frame, 0);
        memset(CVPixelBufferGetBaseAddress(frame), 0xc0, CVPixelBufferGetDataSize(frame));
        CVPixelBufferUnlockBaseAddress(frame, 0);
        CHECK(run_until([&] { return input.readyForMoreMediaData; }));
        [pictures appendPixelBuffer:frame withPresentationTime:CMTimeMake(i, 2)];
        CVPixelBufferRelease(frame);
    }
    [input markAsFinished];
    [writer endSessionAtSourceTime:CMTimeMake(frames, 2)];
    [writer finishWritingWithCompletionHandler:^{}];
    CHECK(run_until([&] { return writer.status == AVAssetWriterStatusCompleted; }));
}

struct Files {
    TempFolder    dir;
    SettingsStore settings{ dir / "settings.json" };
    std::string   root  = dir / "captures", shots = root + "/screenshots", movies = root + "/screen-recordings", notes = root + "/annotations";
    Files() {
        clipboard_of_test();
        set([&](Settings & s) { s.capture_folder = root + "//"; });
    }
    void set(Fn<void(Settings &)> f) { CHECK(settings.update(std::move(f)).has_value()); }
};

// --- Names and files --------------------------------------------------------------------------------------------

TEST("the modes have more than one name") {
    using enum CaptureMode;
    const std::pair<std::string_view, CaptureMode> names[] = { { "area", area }, { "screenshot", area }, { "window", window }, { "win", window }, { "screen", screen }, { "full-screen", screen }, { "fullscreen", screen },
                                                               { "record", record }, { "video", record }, { "text", text }, { "ocr", text }, { "ocr_text", text } };
    for (const auto & [name, mode] : names) CHECK(parse_name<CaptureMode>(name) == mode);
    CHECK(!parse_name<CaptureMode>("") && !parse_name<CaptureMode>("bogus"));
    CHECK_EQ(name_of(text), "text");
}
TEST("a new file has the time in its name, and a number if this name exists") {
    const Files        f;
    const CaptureStore store(f.settings);
    constexpr int64_t  kTime = 1'700'000'000'000;
    const std::string  base  = std::format("{}/Cex Screenshot {}", f.shots, format_time(kTime, "%Y-%m-%d at %H.%M.%S"));
    CHECK(base.contains("/Cex Screenshot 2023-11-1"));
    for (const std::string_view end : { ".png", " (2).png", " (3).png" }) {
        const auto path = store.new_file(CaptureKind::screenshot, "png", kTime);
        CHECK(path && *path == base + std::string(end));
        CHECK(write_file(*path, "x").has_value());
    }
    CHECK(store.new_file(CaptureKind::recording, "mp4", kTime)->starts_with(f.movies + "/Cex Recording 2023-11-1"));
    CHECK(write_file(f.notes, "a file").has_value() && !store.new_file(CaptureKind::annotation, "png"));
}
TEST("without a folder in the settings, the files are in the data folder") {
    Files              f;
    const CaptureStore store(f.settings);
    f.set([](Settings & s) { s.capture_folder = " "; });
    CHECK_EQ(store.root(), data_path());
}
TEST("the list has the pictures and the movies, the newest first") {
    Files         f;
    CaptureStore  store(f.settings);
    const int64_t now = now_ms();
    CHECK(store.list().empty());
    for (const auto & [name, size] : { std::pair("screenshots/a.png", 4), { "screenshots/b.tmp", 3 }, { "screenshots/c.tmp.png", 2 }, { "screenshots/d.txt", 1 }, { "screenshots/e.JPG", 1 }, { "screenshots/v.mp4", 1 },
                                       { "screen-recordings/v.mp4", 6 }, { "screen-recordings/w.tmp", 2 }, { "screen-recordings/x.mov", 5 } }) {
        const std::string path = f.root + "/" + name;
        CHECK(make_folders(folder_of(path)) && write_file(path, std::string(size_t(size), 'x')));
        set_time(path, now - size * 1000);
    }
    CHECK(::symlink((f.shots + "/a.png").c_str(), (f.shots + "/link.png").c_str()) == 0);
    std::string all;
    for (const Capture & c : store.list()) all += std::format("{} {} {} {}|", name_of(c.kind), c.title, c.detail, file_name(c.path));
    CHECK_EQ(all, "screenshot e 1 B e.JPG|screenshot a 4 B a.png|recording x 5 B x.mov|recording v 6 B v.mp4|");

    // It reads the folder again after a change, also if a link points to the folder.
    CHECK(remove_file(f.shots + "/a.png"));
    CHECK_EQ(store.list().size(), 3uz);
    CHECK(::rename(f.shots.c_str(), (f.dir / "elsewhere").c_str()) == 0 && ::symlink((f.dir / "elsewhere").c_str(), f.shots.c_str()) == 0);
    CHECK_EQ(store.list().size(), 3uz);
    CHECK(write_file(f.dir / "elsewhere/new.png", "x").has_value());
    CHECK_EQ(store.list().size(), 4uz);
    // A movie that grows does not change its folder.
    CHECK(::truncate((f.movies + "/v.mp4").c_str(), 4096) == 0);
    store.refresh();
    CHECK(std::ranges::contains(store.list(), "4 KB", &Capture::detail));
}
TEST("the list has at most 200 files") {
    Files        f;
    CaptureStore store(f.settings);
    CHECK(make_folders(f.shots).has_value());
    for (int i = 0; i < 205; ++i) CHECK(write_file(std::format("{}/{}.png", f.shots, i), "x").has_value());
    CHECK_EQ(store.list().size(), 200uz);
}
TEST("the app deletes only its own captures") {
    Files              f;
    const CaptureStore store(f.settings);
    for (const auto & folder : { f.shots, f.movies, f.notes + "/a.cexannotation", f.notes + "/b.hexannotation", f.notes + "/plain", f.dir / "outside.hexannotation" }) CHECK(make_folders(folder).has_value());
    for (const auto & file : { f.shots + "/a.png", f.movies + "/v.mp4", f.root + "/history.sqlite", f.dir / "a.png" }) CHECK(write_file(file, "x").has_value());
    CHECK(::symlink((f.dir / "a.png").c_str(), (f.shots + "/link.png").c_str()) == 0);

    for (const auto & ours : { f.shots + "/a.png", f.movies + "/v.mp4", f.movies + "/../screenshots/a.png", f.notes + "/a.cexannotation", f.notes + "/b.hexannotation", f.notes + "/b.hexannotation/" }) CHECK(store.check_ours(ours).has_value());
    for (const auto & other : { std::string(), f.root + "/history.sqlite", f.shots, f.shots + "/", f.shots + "/.", f.shots + "/..", f.shots + "/missing.png", f.shots + "/a.png/", f.shots + "/link.png", f.notes + "/plain",
                                f.dir / "a.png", f.dir / "outside.hexannotation", f.shots + "/\0a.png"s, f.shots + "/a.png\0"s, std::string(5000, 'x') })
        CHECK(!store.check_ours(other));
    // The app never deletes files behind a link to another folder.
    CHECK(::rename(f.shots.c_str(), (f.dir / "elsewhere").c_str()) == 0 && ::symlink((f.dir / "elsewhere").c_str(), f.shots.c_str()) == 0);
    CHECK(!store.check_ours(f.shots + "/a.png"));
    f.set([](Settings & s) { s.capture_folder = "/"; });
    CHECK(!store.check_ours("/etc/hosts"));
}

// --- The picker -------------------------------------------------------------------------------------------------

TEST("the area of a drag") {
    constexpr Size  kScreen{ 1000, 800 };
    constexpr float kNaN = std::numeric_limits<float>::quiet_NaN(), kInfinite = std::numeric_limits<float>::infinity();
    const auto      area = [&](float x0, float y0, float x1, float y1, bool recording = false) { return selected_area({ x0, y0 }, { x1, y1 }, kScreen, recording); };
    // A click, a line, and numbers that are no numbers select nothing.
    CHECK(area(kNaN, 10, 20, 20).empty() && area(10, 10, 20, kInfinite, true).empty());
    CHECK(area(100, 100, 100, 100).empty() && area(100, 100, 100, 150).empty() && area(100, 100, 150, 100, true).empty());
    CHECK(area(10, 20, 11, 21) == Rect{ 10, 20, 1, 1 });
    CHECK(area(50, 50, 47, 45) == Rect{ 47, 45, 3, 5 });
    CHECK(area(-50, 700, 80, 900) == Rect{ 0, 700, 80, 100 });
    // A recording has at least 36 points, in the direction of the drag and inside of the screen.
    CHECK(area(240, 160, 262, 178, true) == Rect{ 240, 160, 36, 36 });
    CHECK(area(240, 160, 230, 150, true) == Rect{ 204, 124, 36, 36 });
    CHECK(area(990, 790, 995, 795, true) == Rect{ 964, 764, 36, 36 });
    CHECK(area(5, 5, 2, 2, true) == Rect{ 0, 0, 36, 36 });
}
TEST("the label is on the screen, and not under the pointer") {
    constexpr Size kScreen{ 1000, 800 }, kLabel{ 90, 22 };
    CHECK(label_frame({ 100, 100, 300, 200 }, kLabel, kScreen) == Rect{ 205, 189, 90, 22 });
    CHECK(label_frame({ 0, 0, 20, 20 }, kLabel, kScreen) == Rect{ 8, 8, 90, 22 });
    for (float x = 0; x <= kScreen.w; x += 50)
        for (float y = 0; y <= kScreen.h; y += 50) {
            const Rect r = label_frame({ 500, 400, 0, 0 }, kLabel, kScreen, Point{ x, y }), at = label_frame({ x, y, 0, 0 }, kLabel, kScreen, Point{ x, y });
            for (const Rect one : { r, at }) CHECK(one.x >= 8 && one.y >= 8 && one.right() <= 992 && one.bottom() <= 792);
            CHECK(!at.contains(Point{ x, y }));
        }
}

struct PickerTest {
    PickerView                              view;
    std::vector<std::optional<Selection>>   done;
    std::vector<std::vector<OpenWindow>>    reads;  // The windows each time the picker looks for them.
    Stage                                   stage;

    explicit PickerTest(const PickerView::Options & o = {}, size_t screen = 0, const Image & frozen = {})
        : view({ .mode = o.mode == CaptureMode::window ? CaptureMode::area : o.mode, .mic = o.mic, .system_audio = o.system_audio },
               { { .id = 1, .name = "Built-in Display", .frame = { 0, 0, 1200, 800 }, .frozen = frozen }, { .id = 2, .name = "Studio Display", .frame = { 1200, -100, 1000, 600 }, .frozen = frozen } }),
          stage([this, screen](Ui & ui) { view.draw(ui, screen); }, screen ? Size{ 1000, 600 } : Size{ 1200, 800 }, kDark, 1) {
        view.done         = [this](std::optional<Selection> s) { done.push_back(std::move(s)); };
        view.read_windows = [this] {
            reads.push_back({ { 7, "Front", { 300, 200, 200, 200 } }, { 8, "Behind", { 250, 150, 600, 400 } }, { 9, "Far", { 1300, 0, 400, 300 } } });
            return reads.back();
        };
        if (o.mode == CaptureMode::window) view.set_mode(o.mode);
    }
    [[nodiscard]] const Selection & got() const {
        static const Selection kNone{ .target = { .display = 99 } };
        return CHECK(done.size() == 1 && done[0]) ? *done[0] : kNone;
    }
};

TEST("a drag selects an area, in the points of all screens") {
    PickerTest one;
    drag(one.stage, { 100, 120 }, { 400, 300 });
    CHECK(one.got().mode == CaptureMode::area && one.got().target.display == 1 && !one.got().target.window && one.got().target.area == Rect{ 100, 120, 300, 180 });
    CHECK(!one.got().mic && !one.got().system_audio);
    PickerTest two({ .mode = CaptureMode::text }, 1);
    drag(two.stage, { 200, 200 }, { 100, 150 });
    CHECK(two.got().mode == CaptureMode::text && two.got().target.display == 2 && two.got().target.area == Rect{ 1300, 50, 100, 50 });
    // The user can leave the screen during the drag.
    PickerTest out;
    drag(out.stage, { 1100, 700 }, { 1500, 900 });
    CHECK(out.got().target.area == Rect{ 1100, 700, 100, 100 });
}
TEST("a click selects no area, and Escape ends the picker one time") {
    PickerTest t;
    t.stage.click({ 500, 500 });
    CHECK(t.done.empty());
    t.stage.key(key::escape, mod::left_ctrl), t.stage.key(key::escape);  // The user can hold Control for the loupe.
    drag(t.stage, { 100, 120 }, { 400, 300 });
    CHECK(t.done.size() == 1 && !t.done[0]);
    PickerTest button;
    CHECK(button.stage.press("Cancel") && button.done.size() == 1 && !button.done[0]);
}
TEST("a recording is large enough, and tells what it listens to") {
    PickerTest t({ .mode = CaptureMode::record, .mic = true, .system_audio = false });
    CHECK(t.stage.press("Mic") && t.stage.press("Audio"));
    drag(t.stage, { 240, 260 }, { 262, 278 });
    CHECK(t.got().target.area == Rect{ 240, 260, 36, 36 } && !t.got().mic && t.got().system_audio);
    PickerTest full({ .mode = CaptureMode::record });
    CHECK(full.stage.press("Full Screen") && full.got().target.display == 1 && full.got().target.area.empty() && full.got().mic);
}
TEST("the front window under the pointer") {
    PickerTest t({ .mode = CaptureMode::window });
    t.stage.pointer({ 260, 160 });
    t.stage.send({ .kind = Event::Kind::down, .at = { 350, 250 }, .clicks = 1 });  // The press is enough.
    CHECK(t.got().mode == CaptureMode::window && t.got().target.window == 7 && t.got().target.area == Rect{ 300, 200, 200, 200 });
    PickerTest behind({ .mode = CaptureMode::window });
    behind.stage.click({ 50, 700 });
    CHECK(behind.done.empty());  // No window is there.
    behind.stage.click({ 700, 300 });
    CHECK_EQ(behind.got().target.window, 8u);
    PickerTest second({ .mode = CaptureMode::window }, 1);
    second.stage.click({ 200, 200 });
    CHECK(second.got().target.window == 9 && second.got().target.display == 2);
}
TEST("a click on a screen takes the full screen") {
    PickerTest t({ .mode = CaptureMode::screen }, 1);
    t.stage.click({ 500, 300 });
    CHECK(t.got().target.display == 2 && t.got().target.area.empty() && !t.got().target.window);
}
TEST("Space changes between an area and a window, or records the full screen") {
    PickerTest t;
    t.stage.pointer({ 400, 300 });
    t.stage.key(key::space);
    CHECK(t.view.options().mode == CaptureMode::window && t.reads.size() == 1);
    CHECK(t.view.screens[0].parts[0] == Rect{ 300, 200, 200, 200 }.inset(-6));  // The window under the pointer, before it moves.
    CHECK(t.view.key(key::space, 0) && t.view.options().mode == CaptureMode::area);
    // Not while a key repeats, with a modifier, or during a drag.
    CHECK(t.view.key(key::space, 0, true) && t.view.key(key::space, mod::left_ctrl) && !t.view.key(key::a, 0) && t.view.options().mode == CaptureMode::area);
    t.stage.send({ .kind = Event::Kind::down, .at = { 100, 300 }, .clicks = 1 });
    CHECK(t.view.key(key::space, 0) && t.view.options().mode == CaptureMode::area && t.done.empty());

    PickerTest record({ .mode = CaptureMode::record }, 1);
    record.stage.pointer({ 500, 300 });
    CHECK(record.view.key(key::space, 0) && record.got().target.display == 2);
    PickerTest elsewhere({ .mode = CaptureMode::record });  // Without a pointer: the screen with the toolbar.
    CHECK(elsewhere.view.key(key::space, 0) && elsewhere.got().target.display == 1);
}
TEST("the toolbar changes the mode, and a press on it starts no drag") {
    PickerTest t({}, 0, checker(1200, 800));
    int        changes = 0;
    t.view.changed     = [&] { ++changes; };
    for (const auto & [label, mode, frozen] : { std::tuple("Window", CaptureMode::window, false), { "Screen", CaptureMode::screen, true }, { "Record", CaptureMode::record, false }, { "Text", CaptureMode::text, true }, { "Area", CaptureMode::area, true } }) {
        t.stage.advance(1);
        const Rect r = t.stage.find(label)->rect;
        drag(t.stage, r.center(), { r.center().x + 2, r.center().y });
        CHECK(t.view.options().mode == mode && t.view.shows_frozen() == frozen);
    }
    CHECK(t.done.empty() && changes == 5);
    CHECK(!t.view.screens[0].frozen && !t.view.screens[1].frozen);  // A mode that shows the live screen drops the old pictures.
    // The modes stay in the same place when the controls of a recording appear, and no control covers another one.
    const Rect area = t.stage.find("Area")->rect;
    CHECK(t.stage.press("Record"));
    t.stage.advance(1);
    CHECK(near(t.stage.find("Area")->rect, area, 0.01f));
    const auto & all = t.stage.ui().nodes();
    CHECK_EQ(all.size(), 9uz);
    for (size_t i = 0; i < all.size(); ++i)
        for (size_t j = 0; j < i; ++j) CHECK(!all[i].rect.touches(all[j].rect));
}
TEST("the loupe needs the Control key, a picture, and a wide screen") {
    const Image frozen = checker(2400, 1600, 0x28d250, 0xf03cdc, 4);
    const auto  look   = [&](CaptureMode mode, const Image & picture, Mods mods, bool drags = false) {
        PickerTest t({ .mode = mode }, 0, picture);
        t.stage.send({ .kind = Event::Kind::move, .at = { 600, 400 }, .mods = mods });
        if (drags) t.stage.send({ .kind = Event::Kind::down, .at = { 600, 400 }, .clicks = 1, .mods = mods }), t.stage.send({ .kind = Event::Kind::move, .at = { 700, 500 }, .mods = mods });
        return t.stage.pixels();
    };
    for (const bool drags : { false, true }) {
        CHECK(look(CaptureMode::area, frozen, 0, drags) == look(CaptureMode::area, {}, 0, drags));
        CHECK(look(CaptureMode::area, {}, mod::left_ctrl, drags) == look(CaptureMode::area, {}, 0, drags));
        CHECK(changed_pixels(look(CaptureMode::area, frozen, mod::left_ctrl, drags), look(CaptureMode::area, frozen, 0, drags)) > 8000);
    }
    CHECK(look(CaptureMode::text, frozen, mod::left_ctrl) == look(CaptureMode::text, frozen, 0));
}
TEST("a movement of the pointer draws only small parts of the screen again") {
    PickerTest t;
    t.stage.pointer({ 300, 500 });
    float area   = 0;
    bool  covers = false;
    t.view.dirty = [&](size_t screen, Rect r) { CHECK(screen == 0), area += r.w * r.h, covers |= r.contains(Point{ 320, 500 }); };
    t.stage.pointer({ 320, 500 });
    CHECK(covers && area < 1200 * 800 / 10);
}
TEST("the veil is the same on all that the user did not select") {
    for (const Point from : { Point{ 200, 250 }, { 200.3f, 250.6f } })
        for (const Point to : { Point{ 900, 700 }, { 900.4f, 700.7f } }) {
            PickerTest t;
            t.stage.pointer(from);
            t.stage.send({ .kind = Event::Kind::down, .at = from, .clicks = 1 });
            t.stage.pointer(to);
            const auto all  = t.stage.pixels();
            const Rect hole = selected_area(from, to, { 1200, 800 }, false), label = t.view.screens[0].parts[2];
            int        wrong = 0, dark = 0;
            for (int y = 130; y < 800; ++y)  // Below the toolbar.
                for (int x = 0; x < 1200; ++x) {
                    const Point p{ float(x) + 0.5f, float(y) + 0.5f };
                    if (label.contains(p) || (hole.inset(-6).contains(p) && !hole.inset(1).contains(p))) continue;  // The outline.
                    const uint32_t c = all[size_t(y) * 1200 + size_t(x)];
                    dark += c == 0x57000000, wrong += c != (hole.contains(p) ? 0u : 0x57000000u);
                }
            CHECK(wrong == 0 && dark > 300'000);
        }
}

// --- Pictures ---------------------------------------------------------------------------------------------------

TEST("a part of the frozen screens, with exact pixels") {
    const Image        left = checker(2400, 1600, kRed, kCyan, 1), right = checker(1000, 600, 0x112233, 0x445566, 7);
    const FrozenScreen screens[] = { { 1, { 0, 0, 1200, 800 }, left }, { 2, { 1200, -100, 1000, 600 }, right } };
    const auto         a = crop(screens, { .display = 1, .area = { 10.5f, 20, 30, 15 } }, false);
    CHECK(a && a->scale == 2 && a->image.pixels() == Size{ 60, 30 });
    const Pixels all(left), part(a->image);
    CHECK(part(0, 0) == all(21, 40) && part(59, 29) == all(80, 69));
    const auto half = crop(screens, { .display = 1, .area = { 10, 20, 30, 15 } }, true);
    CHECK(half && half->scale == 1 && half->image.pixels() == Size{ 30, 15 });
    const auto b = crop(screens, { .display = 2, .area = { 2100, 400, 500, 500 } }, true);
    CHECK(b && b->image.pixels() == Size{ 100, 100 } && Pixels(b->image)(0, 0) == Pixels(right)(900, 500));
    CHECK(crop(screens, { .display = 2 }, false)->image.pixels() == Size{ 1000, 600 });
    CHECK(crop(screens, { .area = { 1100, 0, 400, 100 } }, false)->scale == 1);  // Most of it is on the second screen.
    CHECK(crop(screens, { .display = 1, .area = { 3, 3, 0.1f, 0.1f } }, false)->image.pixels() == Size{ 1, 1 });
    CHECK(!crop(screens, { .display = 1, .window = 5 }, false) && !crop(screens, { .display = 3 }, false) && !crop({}, { .display = 1 }, false) && !crop(screens, { .display = 1, .area = { 1300, 0, 50, 50 } }, false));
}
TEST("PNG keeps each pixel, and JPEG keeps the size and the scale") {
    const TempFolder dir;
    const Image      picture = checker(160, 120, kRed, kCyan, 2);
    const auto       png = encode({ picture, 2 }, ImageFormat::png), good = encode({ picture, 2 }, ImageFormat::jpeg, 100), bad = encode({ picture, 2 }, ImageFormat::jpeg, 20);
    CHECK(png && good && bad && bad->size() < good->size());
    CHECK(write_file(dir / "a.png", *png) && write_file(dir / "a.jpg", *good));
    CHECK(Pixels(load_picture(dir / "a.png").value()).pixels == Pixels(picture).pixels);
    CHECK(load_picture(dir / "a.jpg")->pixels() == Size{ 160, 120 });
    NSImageRep * const file = [NSBitmapImageRep imageRepWithContentsOfFile:@((dir / "a.png").c_str())];
    CHECK(near(float(file.size.width), 80, 0.1f) && near(float(file.size.height), 60, 0.1f));  // Other apps show it in points.
    CHECK(!encode({}, ImageFormat::png));
}
TEST("the editor opens only real pictures") {
    const TempFolder dir;
    write_png(dir / "good.png");
    CHECK(load_picture(dir / "good.png")->pixels() == Size{ 64, 48 });
    CHECK(write_file(dir / "text.png", "not an image") && write_file(dir / "empty.png", "") && write_file(dir / "short.png", "\x89PNG\r\n"));
    CHECK(::symlink((dir / "good.png").c_str(), (dir / "link.png").c_str()) == 0 && ::mkfifo((dir / "pipe.png").c_str(), 0600) == 0);
    write_png(dir / "wide.png", checker(16'385, 1));
    for (const std::string_view name : { "text.png", "empty.png", "short.png", "link.png", "pipe.png", "missing.png", "wide.png", "" }) CHECK(!load_picture(dir / name));
    CHECK(!load_picture(""));

    // A camera stores how it was turned.
    NSMutableData * const          data = [NSMutableData new];
    const CGImageDestinationRef    file = CGImageDestinationCreateWithData((__bridge CFMutableDataRef)data, CFSTR("public.jpeg"), 1, nullptr);
    CGImageDestinationAddImage(file, checker(64, 48).cg(), (__bridge CFDictionaryRef)@{ (__bridge NSString *)kCGImagePropertyOrientation : @6 });
    CHECK(CGImageDestinationFinalize(file));
    CFRelease(file);
    [data writeToFile:@((dir / "turned.jpg").c_str()) atomically:YES];
    CHECK(load_picture(dir / "turned.jpg")->pixels() == Size{ 48, 64 });
}
TEST("the small picture of a screenshot, and of a movie with its length") {
    const TempFolder dir;
    write_png(dir / "a.png", checker(640, 480));
    write_movie(dir / "v.mp4", 320, 180);
    const auto shot = wait_for(load_capture_preview(dir / "a.png", CaptureKind::screenshot, 100));
    CHECK(shot.picture.pixels() == Size{ 100, 75 } && shot.bytes == file_info(dir / "a.png")->size && shot.duration_ms == 0 && !shot.audio);
    const auto movie = wait_for(load_capture_preview(dir / "v.mp4", CaptureKind::recording, 160));
    CHECK(movie.picture.pixels() == Size{ 160, 90 } && movie.bytes > 0 && !movie.audio);
    CHECK_EQ(movie.duration_ms, 3000);
    {
        AVAudioFile * const      file  = [[AVAudioFile alloc] initForWriting:[NSURL fileURLWithPath:@((dir / "sound.m4a").c_str())] settings:@{ AVFormatIDKey : @(kAudioFormatMPEG4AAC), AVSampleRateKey : @44100, AVNumberOfChannelsKey : @1 } error:nil];
        AVAudioPCMBuffer * const quiet = [[AVAudioPCMBuffer alloc] initWithPCMFormat:file.processingFormat frameCapacity:44100];
        quiet.frameLength = 44100;
        CHECK([file writeFromBuffer:quiet error:nil]);
    }
    const auto sound = wait_for(load_capture_preview(dir / "sound.m4a", CaptureKind::recording, 160));
    CHECK(sound.audio && !sound.picture && std::abs(sound.duration_ms - 1000) < 60);
    CHECK(write_file(dir / "bad.mp4", "no movie") && ::symlink((dir / "a.png").c_str(), (dir / "link.png").c_str()) == 0);
    const auto bad = wait_for(load_capture_preview(dir / "bad.mp4", CaptureKind::recording, 160));
    CHECK(!bad.picture && bad.duration_ms == 0 && bad.bytes == 8);
    for (const std::string_view name : { "link.png", "missing.png" }) CHECK(!wait_for(load_capture_preview(dir / name, CaptureKind::screenshot, 100)).picture);
}
TEST("a blur is as wide as a Gaussian blur, and keeps the light") {
    for (const float sigma : { 5.f, 14.f, 24.f }) {
        Bitmap b{ 161, 161, std::vector<uint32_t>(161 * 161, 0xff000000) };
        for (int y = 60; y <= 100; ++y)
            for (int x = 60; x <= 100; ++x) b.pixels[size_t(y * 161 + x)] = 0xffffffff;
        const auto measure = [&] {
            double light = 0, spread = 0;
            for (int i = 0; i < 161 * 161; ++i) {
                const double v = b.pixels[size_t(i)] & 0xff, x = i % 161 - 80;
                light += v, spread += v * x * x;
            }
            return std::pair(light, spread / light);
        };
        const auto before = measure();
        blur(b, sigma);
        const auto after = measure();
        CHECK(std::abs(after.first / before.first - 1) < 0.02);
        CHECK(std::abs(std::sqrt(after.second - before.second) / sigma - 1) < 0.12);
        CHECK(std::ranges::all_of(b.pixels, [](uint32_t p) { return p >> 24 == 0xff; }));
    }
    // What is outside: the nearest pixel, or a color.
    Bitmap edge{ 40, 40, std::vector<uint32_t>(1600, rgba(0x336699)) }, white = edge;
    blur(edge, 6), blur(white, 6, { .left = rgba(0xffffff) });
    CHECK(std::ranges::all_of(edge.pixels, [](uint32_t p) { return p == rgba(0x336699); }));
    CHECK((white.pixels[0] & 0xff) > 0x60 && white.pixels[39] == rgba(0x336699));
}
TEST("a mosaic has cells of one color, and the secure mask knows nothing about the picture") {
    Bitmap b = Pixels(checker(100, 60, kRed, kCyan, 3));
    pixelate(b, 13);
    // 100 / 13 and 60 / 13 become 8 columns and 5 rows of nearly the same size.
    for (int y = 0; y < 60; ++y)
        for (int x = 0; x < 100; ++x) CHECK(b.pixels[size_t(y * 100 + x)] == b.pixels[size_t((y / 12 * 12) * 100 + (x * 8 / 100 * 100 + 7) / 8)]);
    Bitmap one = Pixels(checker(80, 40, 0, 0xffffff, 1)), two = Pixels(checker(80, 40, 0xff0000, 0x00ff00, 7));
    fake_text(one, 5, 2), fake_text(two, 5, 2);
    CHECK(one.pixels == two.pixels && one.pixels != std::vector(one.pixels.size(), one.pixels[0]));
}

// --- The document of the editor ---------------------------------------------------------------------------------

Drawing with_tool(Tool t, Size size = { 400, 300 }, float scale = 1) {
    Drawing d(size, scale);
    d.pick(t);
    return d;
}
int pull(Drawing & d, Point from, Point to, float fit = 1) {
    d.press(from, fit), d.drag({ (from.x + to.x) / 2, (from.y + to.y) / 2 }), d.drag(to);
    return d.release();
}

TEST("each tool keeps its style") {
    Drawing d({ 400, 300 }, 1);
    CHECK(d.tool == Tool::arrow && d.style().color == 0xed3838 && d.style().size == 4);
    shot::Style blue = d.style();
    blue.color = 0x2477ed, blue.size = 8;
    d.set_style(blue);
    d.pick(Tool::highlight);
    CHECK(d.style().color == 0xffdc00 && d.style().opacity == 40);
    d.pick(Tool::text);
    CHECK_EQ(d.style().size, 24);
    d.pick(Tool::arrow);
    CHECK(d.style() == blue && !d.can_undo());  // The style of a tool is not a change of the picture.
}
TEST("the letters on a color are readable") {
    for (const uint32_t light : { 0xffffff, 0xffdc00, 0xff812d }) CHECK_EQ(shot::contrast(light), 0x171717u);
    for (const uint32_t dark : { 0x171717, 0x2477ed, 0xed3838 }) CHECK_EQ(shot::contrast(dark), 0xffffffu);
}
TEST("a drag draws a mark") {
    for (const Tool t : { Tool::line, Tool::arrow, Tool::shape, Tool::highlight, Tool::spotlight, Tool::redact }) {
        Drawing d = with_tool(t);
        CHECK_EQ(pull(d, { 100, 100 }, { 160, 140 }), 0);
        CHECK(d.now().marks[0]->tool == t && d.now().marks[0]->points == std::vector<Point>{ { 100, 100 }, { 160, 140 } } && !d.selected() && !d.draft());
        // A press without a movement is not a mark, and it is no step for undo.
        CHECK(pull(d, { 200, 200 }, { 202, 202 }) == -1 && d.undo() && !d.can_undo());
    }
    Drawing pen = with_tool(Tool::pen);
    pen.press({ 10, 10 }, 1);
    CHECK(pen.draft() && pen.draft()->points.size() == 1);
    for (int i = 0; i < 4000; ++i) pen.drag({ 10 + float(i % 390), 10 + float(i % 7) * 40 });
    CHECK(pen.release() == 0 && pen.now().marks[0]->points.size() == 1500);  // A pen that never stops needs a limit.
    pen.press({ 50, 50 }, 1);
    CHECK_EQ(pen.release(), 1);  // One press is a dot.
    // In a picture with two pixels for each point, the shortest arrow has 8 pixels.
    Drawing fine = with_tool(Tool::arrow, { 400, 300 }, 2);
    CHECK(pull(fine, { 10, 10 }, { 17, 10 }) == -1 && pull(fine, { 10, 10 }, { 19, 10 }) == 0);
}
TEST("a step has the next number") {
    Drawing d = with_tool(Tool::step);
    for (const float x : { 10.f, 50.f, 90.f }) d.press({ x, 50 }, 1), d.release();
    CHECK(d.now().marks.size() == 3 && d.now().marks[2]->number == 3);
    d.erase(1);
    d.press({ 130, 50 }, 1);
    CHECK_EQ(d.now().marks.back()->number, 4);
}
TEST("undo brings 64 steps back, and a change ends redo") {
    Drawing d({ 400, 300 }, 1);
    CHECK(!d.undo() && !d.redo());
    for (int i = 0; i < 70; ++i) d.add({ .tool = Tool::step, .points = { { 10 + float(i), 20 } }, .number = i + 1 });
    CHECK(d.undo() && d.now().marks.size() == 69 && d.can_redo() && d.redo() && d.now().marks.size() == 70 && !d.can_redo());
    int steps = 0;
    while (d.undo()) ++steps;
    CHECK(steps == 64 && d.now().marks.size() == 6);
    d.redo(), d.select(0), d.erase(0);
    CHECK(!d.can_redo() && d.now().marks.size() == 6 && !d.selected());

    // "Reset All" is one step. The strength of the spotlight stays.
    d.set_crop(Rect{ 10, 10, 80, 60 }), d.set_backdrop(2), d.set_dim(70), d.clear();
    CHECK(d.now().marks.empty() && !d.now().crop && !d.now().backdrop && d.now().dim == 70);
    CHECK(d.undo() && d.now().marks.size() == 6 && d.now().crop == Rect{ 10, 10, 80, 60 } && d.now().backdrop == 2);
    Drawing empty({ 400, 300 }, 1);
    empty.clear();
    CHECK(!empty.can_undo());
}
TEST("the mark under the pointer is the one in front") {
    Drawing d({ 400, 300 }, 1);
    d.add({ .tool = Tool::shape, .points = { { 40, 50 }, { 140, 150 } } });
    d.add({ .tool = Tool::arrow, .points = { { 200, 60 }, { 300, 160 } } });
    d.add({ .tool = Tool::step, .points = { { 320, 220 } }, .number = 1 });
    d.add({ .tool = Tool::pen, .points = { { 20, 240 }, { 80, 260 }, { 120, 230 } } });
    d.add({ .tool = Tool::text, .points = { { 60, 60 } }, .style = { .size = 20 }, .text = "Hello" });
    for (const auto & [p, mark] : { std::pair(Point{ 120, 130 }, 0), { { 250, 110 }, 1 }, { { 320, 220 }, 2 }, { { 80, 260 }, 3 }, { { 70, 70 }, 4 }, { { 380, 20 }, -1 }, { { 250, 60 }, -1 } }) CHECK_EQ(d.mark_at(p), mark);
}
TEST("the user moves a mark, or pulls its handles") {
    Drawing d({ 400, 300 }, 1);
    d.add({ .tool = Tool::shape, .points = { { 40, 50 }, { 140, 150 } } });
    d.add({ .tool = Tool::arrow, .points = { { 200, 60 }, { 300, 160 } } });
    d.pick(Tool::select);
    const auto points = [&](size_t i) { return d.now().marks[i]->points; };
    CHECK(pull(d, { 90, 100 }, { 110, 90 }) == -1 && d.now().selected == 0);
    CHECK(points(0) == std::vector<Point>{ { 60, 40 }, { 160, 140 } });
    pull(d, { 160, 140 }, { 30, 20 });  // The corner crosses the other sides.
    CHECK(points(0) == std::vector<Point>{ { 30, 20 }, { 60, 40 } });
    CHECK(d.undo() && points(0) == std::vector<Point>{ { 60, 40 }, { 160, 140 } } && d.undo() && points(0) == std::vector<Point>{ { 40, 50 }, { 140, 150 } });  // One step for each drag.
    // The first press selects the arrow. Then each end is a handle.
    d.press({ 250, 110 }, 1), d.release();
    CHECK_EQ(d.now().selected, 1);
    pull(d, { 300, 160 }, { 350, 200 }), pull(d, { 200, 60 }, { 180, 40 });
    CHECK(points(1) == std::vector<Point>{ { 180, 40 }, { 350, 200 } });
    // The style belongs to the selected mark.
    shot::Style thick = d.style();
    thick.size = 12;
    d.set_style(thick);
    CHECK(d.now().marks[1]->style.size == 12 && d.styled_tool() == Tool::arrow && d.undo() && d.now().marks[1]->style.size == 4);
    d.press({ 390, 290 }, 1), d.release();
    CHECK(!d.selected() && d.styled_tool() == Tool::select);
    // A small movement of the hand moves nothing, and an undo during a drag ends the drag.
    d.press({ 250, 110 }, 1), d.drag({ 250.5f, 110.5f });
    const auto before = points(1);
    CHECK(points(1) == before);
    d.drag({ 300, 150 }), d.undo(), d.drag({ 10, 10 }), d.release();
    CHECK(points(1) == before);
}
TEST("the handles of a crop") {
    constexpr Size kPicture{ 400, 300 };
    constexpr Rect kCrop{ 50, 50, 100, 80 };
    CHECK(shot::drag_crop(kCrop, { 60, 60 }, { 500, 500 }, 8, kPicture) == Rect{ 300, 220, 100, 80 });
    CHECK(shot::drag_crop(kCrop, { 60, 60 }, { 0, 0 }, 8, kPicture) == Rect{ 0, 0, 100, 80 });
    CHECK(shot::drag_crop(kCrop, {}, { 20, 30 }, 0, kPicture) == Rect{ 20, 30, 130, 100 });
    CHECK(shot::drag_crop(kCrop, {}, { 999, 10 }, 1, kPicture) == Rect{ 50, 10, 100, 120 });
    CHECK(shot::drag_crop(kCrop, {}, { 180.4f, 999 }, 3, kPicture) == Rect{ 50, 50, 130, 80 });
    CHECK(shot::drag_crop(kCrop, {}, { 51, 51 }, 4, kPicture) == Rect{ 50, 50, 4, 4 });
    CHECK(shot::drag_crop(kCrop, {}, { 10, 200 }, 6, kPicture) == Rect{ 10, 50, 140, 150 });
    CHECK(shot::drag_crop({ 0, 0, 3, 2 }, {}, { 0, 0 }, 4, { 3, 2 }) == Rect{ 0, 0, 3, 2 });  // A picture that is smaller than the smallest crop.

    Drawing d = with_tool(Tool::crop);
    pull(d, { 0, 0 }, { 100, 60 });
    CHECK(d.area() == Rect{ 100, 60, 300, 240 });
    pull(d, { 250, 180 }, { 150, 170 });
    CHECK(d.area() == Rect{ 0, 50, 300, 240 });
    pull(d, { 350, 10 }, { 390, 40 });  // Beside the crop: a new one.
    CHECK(d.area() == Rect{ 350, 10, 40, 30 });
    CHECK(d.undo() && d.undo() && d.undo() && !d.now().crop && !d.can_undo());
}

// --- The finished picture ---------------------------------------------------------------------------------------

std::shared_ptr<const Mark> mark(Tool t, std::vector<Point> points, shot::Style style = {}, std::string text = {}, int number = 0) { return std::make_shared<const Mark>(t, std::move(points), style, std::move(text), number); }

TEST("the finished picture has all marks in their order, and hides what the user hides") {
    const Image picture = checker(160, 120, kRed, kCyan, 2);  // Each mask changes such small squares.
    Painter     painter(picture, 1);
    State       s;
    s.marks = {
        mark(Tool::redact, { { 16, 16 }, { 48, 48 } }, { .mask = Mask::pixelate, .strength = 50 }),
        mark(Tool::arrow, { { 60, 30 }, { 100, 30 } }, { .color = 0x26b653 }),
        mark(Tool::redact, { { 64, 16 }, { 96, 48 } }, { .mask = Mask::black }),
        mark(Tool::redact, { { 16, 64 }, { 56, 104 } }, { .mask = Mask::smooth, .strength = 60 }),
        mark(Tool::line, { { 70, 40 }, { 90, 40 } }, { .color = 0xffffff, .size = 3 }),
        mark(Tool::shape, { { 108, 60 }, { 140, 92 } }, { .color = 0xff812d, .shape = shot::Shape::ellipse, .filled = true }),
        mark(Tool::highlight, { { 64, 88 }, { 100, 104 } }, { .color = 0xffdc00, .opacity = 100 }),
        mark(Tool::step, { { 124, 32 } }, { .color = 0x2477ed, .size = 2 }, "", 1),
    };
    for (int i = 0; i < 7; ++i) s.marks.push_back(mark(Tool::text, { { 66, 56 + float(i) } }, { .color = 0x2477ed, .size = 12, .lettering = Lettering(i) }, "OK"));
    s.crop = Rect{ 8, 8, 144, 104 };
    const Image  flat = painter.flatten(s);
    const Pixels p(flat);
    CHECK(flat.pixels() == Size{ 144, 104 });
    CHECK(std::ranges::all_of(p.pixels, [](uint32_t v) { return v >> 24 == 0xff; }));
    // The cells are 32 / 3 pixels, so the first one has 10. Each has one color, and it is not a color of the picture.
    const uint32_t cell = p(8, 8);
    CHECK(cell != kRed && cell != kCyan);
    for (int y = 8; y < 18; ++y)
        for (int x = 8; x < 18; ++x) CHECK_EQ(p(x, y), cell);
    CHECK_EQ(p(72, 22), 0u);         // The black area is above the arrow.
    CHECK_EQ(p(72, 32), 0xffffffu);  // The white line is above the black area.
    CHECK(p(52, 22) == 0x26b653u && p(49, 22) != 0x26b653u);  // The arrow begins at 60 - 8, with a round end.
    // The blur has nearly one color where the picture had two.
    const auto red = [&](int x, int y) { return int(p(x, y) >> 16); };
    CHECK(std::abs(red(28, 76) - red(30, 76)) < 20 && p(28, 76) != kRed && p(28, 76) != kCyan);
    CHECK_EQ(p(116, 68), 0xff812du);
    CHECK(p(60, 84) == 0xff1c00 || p(60, 84) == 0x0fc100);  // The highlight multiplies: red stays red, and cyan loses its blue.
    CHECK_EQ(p(116, 4), Pixels(picture)(124, 12));  // Above the step.
    CHECK(near(float(red(110, 24)), 0x24, 2));

    // The backdrop needs space on each side.
    s.backdrop = 1;
    const Image framed = painter.flatten(s);
    CHECK(Painter::margin(s, *s.crop) == 24 && framed.pixels() == Size{ 192, 152 } && Pixels(framed)(24 + 72, 24 + 32) == 0xffffff);
    CHECK(Pixels(framed)(0, 0) != Pixels(framed)(191, 151));
}
TEST("the secure mask gives the same pixels for each picture") {
    const auto hidden = [](const Image & picture) {
        Painter painter(picture, 1);
        State   s;
        s.marks = { mark(Tool::redact, { { 10, 8 }, { 70, 32 } }, { .mask = Mask::secure }) };
        s.crop  = Rect{ 10, 8, 60, 24 };
        return Pixels(painter.flatten(s)).pixels;
    };
    CHECK(hidden(checker(80, 40, 0, 0xffffff, 1)) == hidden(checker(80, 40, 0xff0000, 0x00ff00, 7)));
}
TEST("the spotlight darkens everything outside of its area") {
    Painter painter(checker(60, 60, 0xffffff, 0xffffff), 1);
    State   s;
    s.dim   = 50;
    s.marks = { mark(Tool::spotlight, { { 20, 20 }, { 40, 40 } }) };
    const Pixels p(painter.flatten(s));
    CHECK(p(30, 30) == 0xffffff && near(float(p(4, 4) & 0xff), 128, 1));
}
TEST("a mask hides the marks below it, also after they changed") {
    Painter painter(checker(120, 80, 0xffffff, 0xffffff), 1);
    State   s;
    s.marks = { mark(Tool::shape, { { 30, 20 }, { 70, 60 } }, { .color = 0x171717, .filled = true }), mark(Tool::redact, { { 20, 10 }, { 80, 70 } }, { .mask = Mask::pixelate, .strength = 80 }) };
    const Pixels black(painter.flatten(s));
    s.marks[0]     = mark(Tool::shape, { { 30, 20 }, { 70, 60 } }, { .color = 0x26b653, .filled = true });
    const Pixels green(painter.flatten(s));
    CHECK(black(50, 40) != green(50, 40) && (green(50, 40) >> 8 & 0xff) > (green(50, 40) >> 16));
    s.marks.erase(s.marks.begin());
    CHECK_EQ(Pixels(painter.flatten(s))(50, 40), 0xffffffu);
}
TEST("a mask does not show a text while the user edits this text") {
    Painter painter(checker(120, 80, 0xffffff, 0xffffff), 1);
    State   s;
    s.marks = { mark(Tool::text, { { 24, 20 } }, { .color = 0x171717, .size = 30 }, "OK"), mark(Tool::redact, { { 10, 10 }, { 110, 70 } }, { .mask = Mask::pixelate }) };
    const auto drawn = [&](int hidden) { return Bitmap::draw(120, 80, [&](Canvas & c) { painter.draw(c, s, { 0, 0, 120, 80 }, { 0, 0, 120, 80 }, nullptr, hidden); }).pixels; };
    const auto white = [](const std::vector<uint32_t> & pixels) { return std::ranges::all_of(pixels, [](uint32_t p) { return p == 0xffffffff; }); };
    const auto before = drawn(-1);
    CHECK(!white(before) && white(drawn(0)));
    CHECK(drawn(-1) == before);  // The user pressed Esc.
}
TEST("the window shows the same picture as the file") {
    Painter painter(checker(300, 200, 0xe8ecf2, 0xb8c4d8, 25), 1);
    State   s;
    s.marks = { mark(Tool::arrow, { { 40, 40 }, { 200, 120 } }), mark(Tool::redact, { { 150, 20 }, { 260, 80 } }, { .mask = Mask::smooth }), mark(Tool::text, { { 40, 130 } }, { .color = 0x2477ed, .size = 24, .lettering = Lettering::pill }, "Look here") };
    s.crop     = Rect{ 20, 10, 260, 180 };
    s.backdrop = 3;
    const float  space = Painter::margin(s, *s.crop);
    const Pixels file(painter.flatten(s));
    const Pixels window(Image::draw({ 260 + 2 * space, 180 + 2 * space }, 1, [&](Canvas & c) { painter.draw(c, s, *s.crop, { space, space, 260, 180 }); }));
    CHECK(file.pixels == window.pixels);
}

// --- The window of the editor -----------------------------------------------------------------------------------

struct EditorTest {
    TempFolder               dir;
    SettingsStore            settings{ dir / "settings.json" };
    NSPasteboard *           clipboard = clipboard_of_test();
    int                      closed = 0, saved = 0;
    std::vector<std::string> pinned, revealed;
    std::string              save_as;  // What the user selects in the panel.
    shot::Editor             editor;
    Drawing &                drawing = editor.drawing();
    Stage                    stage;

    explicit EditorTest(std::string_view name = "shot.png", Size window = { 1100, 700 }, const Image & picture = checker(400, 300))
        : editor(settings, dir / name, picture, 1, false), stage([this](Ui & ui) { editor.draw(ui); }, window, kDark, 1) {
        editor.closed      = [this] { ++closed; };
        editor.saved       = [this] { ++saved; };
        editor.pin         = [this](const std::string & path) { pinned.push_back(path); };
        editor.reveal      = [this](const std::string & path) { revealed.push_back(path); };
        editor.choose_path = [this](const std::string & n) { return CHECK_EQ(n, file_name(editor.path())), save_as; };
    }
    [[nodiscard]] const std::vector<std::shared_ptr<const Mark>> & marks() const { return drawing.now().marks; }
    [[nodiscard]] bool shows(std::string_view label) const { return stage.find(label) != nullptr; }
    // The place of a pixel of the picture in the window, without a backdrop.
    [[nodiscard]] Rect  picture() const { return stage.find("Screenshot")->rect.inset(drawing.tool == Tool::crop ? 12 : 4); }
    [[nodiscard]] Point at(float x, float y) const {
        const Rect  r = picture(), part = drawing.tool == Tool::crop ? Rect{ 0, 0, drawing.size.w, drawing.size.h } : drawing.area();
        const float k = r.w / part.w;
        return { r.x + (x - part.x) * k, r.y + (y - part.y) * k };
    }
    void draw(float x0, float y0, float x1, float y1) { drag(stage, at(x0, y0), at(x1, y1)); }
    void press(std::initializer_list<std::string_view> labels) {
        for (const auto label : labels)
            if (!CHECK(stage.press(label))) std::println("    no control \"{}\"", label);
    }
    void type(std::string_view text) { stage.type(text), stage.key(key::enter); }
    void letter(std::string_view c) { stage.key(200, 0, std::string(c)); }
    void write(std::string_view text, float x, float y) { letter("t"), stage.click(at(x, y)), type(text); }
};

TEST("the user draws on the picture") {
    EditorTest e;
    e.draw(100, 100, 260, 200);
    CHECK(e.marks().size() == 1 && e.marks()[0]->tool == Tool::arrow);
    CHECK(near(e.marks()[0]->points[0], { 100, 100 }) && near(e.marks()[0]->points[1], { 260, 200 }));
    // The keys select the tools, and each tool has a button.
    for (const auto & t : shot::kTools) {
        e.letter(std::string(1, t.key));
        CHECK(e.drawing.tool == t.tool && e.stage.find(t.name)->value == "1");
        CHECK(e.stage.press("Select") && e.drawing.tool == Tool::select && e.stage.press(t.name) && e.drawing.tool == t.tool);
    }
    e.letter("X");
    CHECK(e.drawing.tool == Tool::crop);
    e.letter("N");
    e.stage.click(e.at(50, 50)), e.stage.click(e.at(90, 50));
    CHECK(e.marks().size() == 3 && e.marks()[2]->number == 2);
    // A drag that leaves the picture ends at its edge.
    e.letter("r");
    drag(e.stage, e.at(200, 100), { 1099, 699 });
    CHECK(near(e.marks()[3]->points[1], { 400, 300 }));
}
TEST("the toolbar shows what a tool can do") {
    using All = std::vector<std::string_view>;
    EditorTest                                 e;
    const std::pair<std::string_view, All>     tools[] = {
        { "Select", {} }, { "Pen", { "Color", "Width" } }, { "Line", { "Color", "Width" } }, { "Arrow", { "Color", "Width", "Comment" } }, { "Shape", { "Color", "Width", "Filled" } }, { "Highlight", { "Color", "Opacity" } },
        { "Spotlight", { "Dim" } }, { "Redact", { "Redaction" } }, { "Text", { "Color", "Font Size", "Text Style" } }, { "Step", { "Color", "Width" } }, { "Crop", { "Reset", "Done" } },
    };
    for (const auto & [tool, controls] : tools) {
        e.press({ tool });
        for (const std::string_view c : { "Color", "Width", "Comment", "Filled", "Opacity", "Dim", "Strength", "Redaction", "Font Size", "Text Style", "Background", "Reset", "Done" }) CHECK_EQ(e.shows(c), std::ranges::contains(controls, c));
    }
}
TEST("a popover sets the style of the tool") {
    EditorTest e;
    e.press({ "Color", "#2477ED" });
    CHECK(e.drawing.style().color == 0x2477ed && !e.shows("#2477ED"));
    e.press({ "Width", "12 px", "Pen", "Color", "Color" });  // The second press closes the popover.
    CHECK(!e.shows("#2477ED") && e.drawing.style().color == 0xed3838);
    e.press({ "Arrow" });
    CHECK(e.drawing.style().size == 12 && e.drawing.style().color == 0x2477ed);
    e.press({ "Highlight", "Color", "#4CDEEF", "Opacity", "Strong" });
    CHECK(e.drawing.style().color == 0x4cdeef && e.drawing.style().opacity == 80);
    e.press({ "Text", "Text Style", "Pill", "Background", "Medium", "Font Size" });
    e.stage.send({ .kind = Event::Kind::scroll, .at = e.stage.find("24 px")->rect.center(), .scroll = { 0, -400 } });  // Not all sizes have room.
    e.press({ "144 px" });
    CHECK(e.drawing.style().size == 144 && e.drawing.style().lettering == Lettering::pill && e.drawing.style().background == 60);
    e.press({ "Redact", "Redaction", "Pixelate" });
    CHECK(e.drawing.style().mask == Mask::pixelate && e.shows("Strength"));
    // "Shape" is a tool and its option. A press on the option opens the shapes.
    e.press({ "Shape", "Filled" });
    const auto shape = std::ranges::find_last(e.stage.ui().nodes(), "Shape", &AxNode::label);
    e.stage.click(shape.front().rect.center());
    e.press({ "Ellipse" });
    CHECK(e.drawing.style().filled && e.drawing.style().shape == shot::Shape::ellipse);
    e.stage.click(e.stage.find("Width")->rect.center());
    CHECK(!e.shows("12 px"));  // A filled shape has no line.
    // A press beside a popover closes it and draws.
    e.press({ "Arrow", "Color" });
    e.draw(100, 200, 200, 200);
    CHECK(!e.shows("#2477ED") && e.marks().size() == 1);
}
TEST("the user types a text on the picture") {
    EditorTest e;
    e.write("Hi", 120, 120);
    CHECK(e.marks().size() == 1 && e.marks()[0]->text == "Hi" && near(e.marks()[0]->points[0], { 120, 120 }));
    // No text, or Escape: no mark. The next press beside the field only ends the text.
    e.write("  ", 50, 50), e.stage.click(e.at(50, 50)), e.stage.type("no"), e.stage.key(key::escape);
    CHECK(e.marks().size() == 1 && !e.closed);
    e.stage.click(e.at(50, 50)), e.stage.type("one"), e.stage.click(e.at(300, 250));
    CHECK(e.marks().size() == 2 && !e.shows("Type…"));
    e.stage.click(e.at(50, 200)), e.stage.type("two");
    e.press({ "Select" });  // Another tool also ends the text.
    CHECK(e.marks().size() == 3 && e.marks()[2]->text == "two");
    // A double click changes a text.
    const Point p = e.at(125, 130);
    e.stage.click(p), e.stage.send({ .kind = Event::Kind::down, .at = p, .clicks = 2 }), e.stage.send({ .kind = Event::Kind::up, .at = p });
    CHECK(e.shows("Type…"));
    e.type("Hello");
    CHECK(e.marks().size() == 3 && e.marks()[0]->text == "Hello");
}
TEST("an arrow can have a comment") {
    EditorTest e;
    e.press({ "Comment" });
    e.draw(100, 250, 260, 200);
    CHECK(e.shows("Add a comment…"));
    e.stage.type("Too wide"), e.press({ "Save Comment" });
    CHECK(e.marks()[0]->text == "Too wide" && e.shows("Too wide"));  // The pin at the start of the arrow.
    e.stage.click(e.at(100, 250));
    CHECK_EQ(e.stage.find("Add a comment…")->value, "Too wide");
    e.type("Much too wide");
    CHECK_EQ(e.marks()[0]->text, "Much too wide");
    e.press({ "Much too wide", "Delete" });
    CHECK(e.marks().size() == 1 && e.marks()[0]->text.empty());
    e.press({ "Comment" });
    e.stage.type("forgotten"), e.stage.key(key::escape);
    CHECK(e.marks()[0]->text.empty() && !e.shows("Add a comment…"));
}
TEST("the keys of the editor") {
    EditorTest e;
    e.draw(100, 100, 260, 200), e.draw(100, 200, 260, 250);
    constexpr Mods kCmd = mod::left_cmd, kShift = mod::left_cmd | mod::left_shift;
    e.stage.key(key::z, kCmd);
    CHECK_EQ(e.marks().size(), 1uz);
    e.stage.key(key::z, kShift);
    CHECK_EQ(e.marks().size(), 2uz);
    e.press({ "Undo", "Undo" });
    CHECK(e.marks().empty() && !e.stage.find("Undo")->enabled);
    e.press({ "Redo", "Redo" });
    // Delete needs a selected mark.
    e.stage.key(key::backspace);
    CHECK_EQ(e.marks().size(), 2uz);
    e.letter("v"), e.stage.click(e.at(180, 150)), e.stage.key(key::backspace);
    CHECK(e.marks().size() == 1 && near(e.marks()[0]->points[0], { 100, 200 }));
    e.stage.click(e.at(180, 225)), e.stage.key(key::forward_delete);
    CHECK(e.marks().empty());
    e.stage.key(key::w, kCmd);
    CHECK_EQ(e.closed, 1);
}
TEST("Escape goes back one step at a time") {
    EditorTest e;
    e.draw(100, 100, 260, 200);
    e.letter("v"), e.stage.click(e.at(180, 150)), e.press({ "Color" });
    CHECK(e.shows("#2477ED") && e.drawing.selected());
    e.stage.key(key::escape);
    CHECK(!e.shows("#2477ED") && e.drawing.selected());
    e.stage.key(key::escape);
    CHECK(!e.drawing.selected() && !e.closed);
    e.letter("c"), e.stage.key(key::escape);
    CHECK(e.drawing.tool == Tool::select && !e.closed);
    e.stage.key(key::escape);
    CHECK_EQ(e.closed, 1);
}
TEST("the zoom has limits, and the picture stays in the middle") {
    EditorTest  e;
    const Point middle = e.picture().center();
    // How much of the picture 100 points of the window show.
    const auto shown = [&] {
        drag(e.stage, middle, { middle.x + 100, middle.y });
        const auto points = e.marks()[0]->points;
        CHECK(near(points[0], { 200, 150 }));
        e.drawing.undo();
        return points[1].x - points[0].x;
    };
    const float start = shown();
    const auto  press = [&](std::string_view key, int times) {
        for (int i = 0; i < times; ++i) e.stage.key(200, mod::left_cmd, std::string(key));
        return start / shown();
    };
    CHECK(near(press("=", 1), 1.25f, 0.01f) && near(press("+", 12), 4, 0.03f) && near(press("-", 30), 0.5f, 0.01f));
    e.stage.key(key::digits[0], mod::left_cmd);
    CHECK(near(shown(), start, 0.01f));
}
TEST("the user crops the picture") {
    EditorTest e;
    e.press({ "Crop" });
    CHECK(!e.stage.find("Reset")->enabled);
    e.draw(0, 0, 100, 60);
    CHECK(near(e.drawing.area(), { 100, 60, 300, 240 }) && e.stage.find("Reset")->enabled);
    e.stage.key(key::enter);
    CHECK(e.drawing.tool == Tool::select && near(e.picture().w / e.picture().h, 1.25f, 0.02f));  // Only the part shows.
    e.press({ "Crop", "Reset" });
    CHECK(!e.drawing.now().crop);
    e.draw(400, 300, 200, 150);
    e.press({ "Done" });
    CHECK(e.drawing.tool == Tool::select && near(e.drawing.area(), { 0, 0, 200, 150 }));
}
TEST("a movement of the slider is one step for undo") {
    EditorTest e;
    e.press({ "Redact", "Redaction", "Blur (smooth)" });
    e.draw(50, 100, 150, 200);
    e.letter("v"), e.stage.click(e.at(100, 150));
    CHECK(e.marks()[0]->style.strength == 40 && e.stage.find("Strength")->value == "40");
    const Rect r = e.stage.find("Strength")->rect;
    drag(e.stage, { r.x + 10, r.center().y }, { r.right() + 50, r.center().y });
    CHECK_EQ(e.marks()[0]->style.strength, 100);
    e.press({ "Undo" });
    CHECK(e.marks().size() == 1 && e.marks()[0]->style.strength == 40);
    e.press({ "Spotlight" });
    const Rect dim = e.stage.find("Dim")->rect;
    drag(e.stage, dim.center(), { dim.x - 20, dim.center().y });
    CHECK_EQ(e.drawing.now().dim, 0);
    e.press({ "Undo" });
    CHECK_EQ(e.drawing.now().dim, 40);
}
TEST("the More popover: marks, backdrop, and reset") {
    EditorTest e;
    e.press({ "More" });
    CHECK(!e.stage.find("Marks (0)")->enabled && !e.stage.find("Delete")->enabled && !e.stage.find("Reset All")->enabled);
    e.press({ "More" });
    CHECK(!e.shows("Reset All"));
    e.draw(100, 100, 260, 200), e.write("Hi", 50, 50);
    e.press({ "More", "Marks (2)" });
    CHECK(e.shows("1. Arrow") && e.shows("2. Text · Hi"));
    e.press({ "1. Arrow" });
    CHECK(e.drawing.now().selected == 0 && e.drawing.tool == Tool::select);
    e.press({ "More", "Marks (2)", "Delete Mark" });  // The first row is the mark in front.
    CHECK(e.marks().size() == 1 && e.marks()[0]->tool == Tool::arrow && e.drawing.now().selected == 0);
    e.press({ "More", "More", "Backdrop Frame…", "Teal" });  // The first press closes the list.
    CHECK(e.drawing.now().backdrop == 2 && !e.shows("Teal"));
    e.press({ "More", "Delete" });
    CHECK(e.marks().empty());
    e.press({ "More", "Reset All" });
    CHECK(!e.drawing.now().backdrop);
    e.press({ "More", "Reveal in Finder", "More", "Close" });
    CHECK(e.revealed == std::vector{ e.editor.path() } && e.closed == 1);
}
TEST("Save writes the finished picture into the same file") {
    EditorTest e;
    e.draw(100, 100, 260, 200);
    e.press({ "Save" });
    const Pixels file(load_picture(e.editor.path()).value());
    CHECK(e.saved == 1 && file.w == 400 && file.h == 300 && file(180, 150) == 0xed3838);
    // "Save As…" uses the format of the new name, and this file is the one that the editor has now.
    e.save_as = e.dir / "copy.jpg";
    e.stage.key(key::s, mod::left_cmd | mod::left_shift);
    CHECK(run_until([&] { return e.saved == 2; }) && e.editor.path() == e.save_as && read_file(e.save_as)->starts_with("\xff\xd8"));
    e.stage.key(key::s, mod::left_cmd);
    CHECK_EQ(e.saved, 3);
    e.save_as = "";  // The user closes the panel.
    e.press({ "Actions", "Save As…" });
    settle();
    CHECK(e.saved == 3 && e.editor.path() == e.dir / "copy.jpg");

    // A picture in another format keeps its file, and so does a file that nobody can write.
    for (const std::string_view name : { "photo.heic", "missing/shot.png" }) {
        EditorTest other(name);
        other.save_as = other.dir / "new.png";
        other.stage.key(key::s, mod::left_cmd);
        CHECK(run_until([&] { return other.saved == 1; }) && !file_info(other.dir / name) && other.editor.path() == other.save_as);
    }
}
TEST("Copy puts the full picture on the clipboard") {
    EditorTest e("shot.png", { 700, 400 }, checker(1600, 1200));  // A small window does not make the picture smaller.
    e.draw(200, 200, 900, 700);
    [e.clipboard clearContents];
    e.press({ "Copy" });
    const auto on_clipboard = [&] { return (NSBitmapImageRep *)[NSBitmapImageRep imageRepWithData:[e.clipboard dataForType:NSPasteboardTypePNG] ?: NSData.data]; };
    CHECK(on_clipboard().pixelsWide == 1600 && on_clipboard().pixelsHigh == 1200);
    e.press({ "Actions", "Pin to Screen" });
    CHECK(e.pinned.size() == 1 && load_picture(e.pinned[0])->pixels() == Size{ 1600, 1200 } && !e.saved);
    remove_file(e.pinned[0]);
}
TEST("the Actions popover searches") {
    EditorTest e;
    e.stage.press("Actions");
    CHECK(e.shows("Copy Image") && e.shows("Save As…") && e.shows("Pin to Screen") && e.shows("Reveal in Finder"));
    e.stage.type("finder");
    CHECK(!e.shows("Copy Image") && e.shows("Reveal in Finder"));
    e.stage.key(key::enter);
    CHECK(e.revealed.size() == 1 && !e.shows("Search actions…"));
    e.stage.press("Actions"), e.stage.key(key::up), e.stage.key(key::enter);  // From the first row to the last one.
    CHECK_EQ(e.revealed.size(), 2uz);
    e.stage.press("Actions"), e.stage.key(key::down), e.stage.key(key::down), e.stage.key(key::enter);
    CHECK_EQ(e.pinned.size(), 1uz);
    remove_file(e.pinned[0]);
    e.stage.press("Actions"), e.stage.type("nothing like this"), e.stage.key(key::enter);
    CHECK(e.shows("Search actions…"));
    e.stage.key(key::escape);
    CHECK(!e.shows("Search actions…") && !e.closed);
}
TEST("no control covers another one, in a window of each size") {
    for (const float w : { 588.f, 620.f, 760.f, 920.f, 1040.f, 1280.f }) {
        EditorTest e("shot.png", { w, 640 });
        for (const auto & t : shot::kTools)
            for (const bool labels : { false, true }) {
                e.press({ t.name });
                if (labels && t.tool == Tool::text) e.drawing.set_style({ .size = 144, .lettering = Lettering::pill });
                if (labels && t.tool == Tool::redact) e.drawing.set_style({ .mask = Mask::smooth });
                e.stage.advance(0.5);
                std::vector<AxNode> bar = e.stage.ui().nodes();
                std::erase_if(bar, [](const AxNode & n) { return n.label == "Screenshot"; });
                for (const auto & a : bar) CHECK(a.rect.x >= 10 && a.rect.right() <= w - 10 && a.rect.bottom() <= 48);
                std::ranges::sort(bar, {}, [](const AxNode & n) { return n.rect.x; });
                for (const auto & [a, b] : std::views::zip(bar, std::views::drop(bar, 1))) CHECK(a.rect.right() <= b.rect.x + 0.01f);
                for (const std::string_view always : { "Crop", "Actions", "More", "Copy" }) CHECK(e.shows(always));
            }
        // In a narrow window, "Undo" and "Redo" are in the popover.
        e.press({ "Arrow" });
        e.draw(100, 100, 260, 200);
        e.press({ "More", "Undo" });
        CHECK(e.marks().empty());
    }
}

// --- Cards, pins, and the pill ----------------------------------------------------------------------------------

struct CardTest {
    ThumbnailCard                card;
    std::vector<ThumbnailAction> done;
    Stage                        stage;

    explicit CardTest(CaptureKind kind, const Image & picture = checker(400, 300), int64_t bytes = 1'500'000)
        : card({ "/none/a.png", kind }), stage([this](Ui & ui) { card.draw(ui); }, ThumbnailCard::size, kDark, 1) {
        card.action = [this](ThumbnailAction a) { done.push_back(a); };
        card.look   = ThumbnailCard::make_look({ .picture = picture, .bytes = bytes, .duration_ms = 65'200, .audio = true });
        stage.send({});
    }
};

TEST("the buttons of a card") {
    using enum ThumbnailAction;
    CardTest t(CaptureKind::screenshot);
    const std::pair<std::string_view, ThumbnailAction> buttons[] = { { "Dismiss", dismiss }, { "Pin to screen", pin }, { "Annotate", open }, { "Move to Trash", trash }, { "Copy", copy } };
    for (const auto & [label, action] : buttons) {
        t.stage.click(t.stage.find(label)->rect.center());
        CHECK(t.done == std::vector{ action });
        t.done.clear();
    }
    CHECK(t.stage.find("Copied") && !t.stage.find("Copy") && !t.card.idle());
    t.stage.advance(1.7);
    CHECK(t.stage.find("Copy") && !t.stage.find("Copied"));
    t.stage.click({ 60, 70 });  // Beside the buttons.
    CHECK(t.done == std::vector{ open });

    CardTest movie(CaptureKind::recording);
    CHECK(!movie.stage.find("Pin to screen") && !movie.stage.find("More"));
    CHECK(movie.stage.press("Open video editor") && movie.stage.press("Reveal in Finder") && movie.done == std::vector{ open, reveal });
}
TEST("the menus of a card") {
    using enum ThumbnailAction;
    const auto right_click = [](CardTest & t) { return t.stage.pointer({ 60, 70 }), t.stage.send({ .kind = Event::Kind::right_down, .at = { 60, 70 } }), t.stage.take_menu(); };
    CardTest   t(CaptureKind::screenshot);
    CHECK(t.stage.press("More"));
    CHECK_EQ(titles(t.stage.take_menu()), "Copy Image|Open in Editor|Pin to Screen|Reveal in Finder|-|Move to Trash");
    const auto menu = right_click(t);
    CHECK_EQ(titles(menu), "Open in Editor|Pin to Screen|Copy Image|Reveal in Finder|-|Dismiss|Move to Trash");
    for (const std::string_view title : { "Open in Editor", "Pin to Screen", "Copy Image", "Reveal in Finder", "Dismiss", "Move to Trash" }) choose(menu, title);
    CHECK(t.done == std::vector{ open, pin, copy, reveal, dismiss, trash });
    CardTest movie(CaptureKind::recording);
    CHECK_EQ(titles(right_click(movie)), "Open Video Editor|Copy|Reveal in Finder|-|Dismiss|Move to Trash");
}
TEST("a drag of a card does not open it, and a card with the pointer is not idle") {
    CardTest t(CaptureKind::screenshot);
    CHECK(t.card.idle());
    drag(t.stage, { 60, 70 }, { 90, 90 });
    CHECK(t.done.empty() && !t.card.idle());
    t.stage.pointer({ -50, -50 });
    CHECK(t.card.idle());
}
TEST("a card shows its buttons only with the pointer, and works without a picture") {
    CardTest   t(CaptureKind::screenshot, {});
    const auto look = [&](Point p) { return t.stage.pointer(p), t.stage.advance(1), t.stage.pixels(); };
    const auto rest = look({ -50, -50 }), hover = look({ 100, 70 });
    CHECK(changed_pixels(rest, hover) > 5000 && look({ -50, -50 }) == rest);
    // Only a movie and an annotation have a badge.
    CardTest movie(CaptureKind::recording), broken(CaptureKind::recording, checker(400, 300), 0), shot(CaptureKind::screenshot);
    CHECK(changed_pixels(movie.stage.pixels(), shot.stage.pixels()) > 1000 && broken.stage.pixels() == shot.stage.pixels());
}
TEST("the places of the cards") {
    constexpr Rect kVisible{ 100, 50, 1000, 800 };
    const auto     at = [&](Corner c, size_t i) { return thumbnail_frame(kVisible, c, i); };
    CHECK(at(Corner::bottom_left, 0) == Rect{ 124, 682, 204, 144 } && at(Corner::bottom_left, 1) == Rect{ 124, 526, 204, 144 });
    CHECK(at(Corner::top_right, 0) == Rect{ 872, 74, 204, 144 } && at(Corner::top_right, 2) == Rect{ 872, 386, 204, 144 });
    CHECK(at(Corner::top_left, 0) == Rect{ 124, 74, 204, 144 } && at(Corner::bottom_right, 0) == Rect{ 872, 682, 204, 144 });
    CHECK(thumbnail_room(kVisible) == 4 && thumbnail_room({ 0, 0, 1000, 100 }) == 1 && thumbnail_room({ 0, 0, 1000, 5000 }) == 6);
}
TEST("a new card is the first one, and a capture has only one card") {
    Files                                                f;
    ThumbnailStack                                       stack(f.settings, false);
    std::vector<std::pair<ThumbnailAction, std::string>> done;
    stack.action = [&](ThumbnailAction a, const Thumbnail & t) { done.emplace_back(a, t.path); };
    for (const std::string_view name : { "a", "b", "a" }) stack.push({ std::string(name) });
    CHECK(stack.paths() == std::vector<std::string>{ "a", "b" });
    stack.remove("b"), stack.remove("missing");
    CHECK(stack.paths() == std::vector<std::string>{ "a" });
    for (int i = 0; i < 9; ++i) stack.push({ std::to_string(i) });
    CHECK(stack.paths().size() <= 6 && stack.paths()[0] == "8");
}
TEST("a pin has room for its buttons, and it fits on the screen") {
    constexpr Rect kVisible{ 0, 0, 1000, 800 };
    CHECK(pin_size({ 800, 600 }, 2, kVisible) == Size{ 400, 300 });
    CHECK(pin_size({ 40, 30 }, 2, kVisible) == Size{ 120, 90 });
    CHECK(pin_size({ 4000, 100 }, 1, kVisible) == Size{ 650, 80 });
    CHECK(pin_size({ 100, 9000 }, 1, kVisible) == Size{ 120, 520 });
    CHECK(pin_zoom({ 400, 300 }, 0.01f) == 0.25f && pin_zoom({ 400, 300 }, 9) == 4 && near(pin_zoom({ 120, 90 }, 0.1f), 64 / 120.f, 0.01f));
}
TEST("a pin listens to buttons, keys, and fingers") {
    using enum PinAction;
    PinView                view(checker(400, 300));
    std::vector<PinAction> done;
    float                  zoom = 1;
    view.action = [&](PinAction a) { done.push_back(a); }, view.zoom = [&](float f) { zoom *= f; };
    Stage      stage([&](Ui & ui) { view.draw(ui); }, { 400, 300 }, kDark, 1);
    const auto did = [&] { return std::exchange(done, {}); };
    CHECK(stage.press("Close") && stage.press("Reset Size") && stage.press("Copy Image") && did() == std::vector{ close, reset, copy });
    stage.key(key::escape), stage.key(key::w, mod::left_cmd), stage.key(key::c, mod::left_cmd), stage.key(key::digits[0], 0, "0");
    CHECK(did() == std::vector{ close, close, copy, reset });
    stage.key(200, 0, "+"), stage.key(200, 0, "=");
    CHECK(near(std::exchange(zoom, 1), 1.21f, 0.001f));
    stage.key(200, 0, "-");
    CHECK(near(std::exchange(zoom, 1), 0.909f, 0.001f));
    const Point middle{ 200, 150 };
    stage.send({ .kind = Event::Kind::pinch, .at = middle, .scroll = { 0, 0.25f } });
    CHECK(near(std::exchange(zoom, 1), 1.25f, 0.001f));
    stage.send({ .kind = Event::Kind::scroll, .at = middle, .scroll = { 0, 50 } });
    CHECK(std::exchange(zoom, 1) > 1.1f);
    stage.send({ .kind = Event::Kind::down, .at = middle, .clicks = 2 });
    CHECK(did() == std::vector{ close });
    stage.send({ .kind = Event::Kind::right_down, .at = middle });
    const auto menu = stage.take_menu();
    CHECK_EQ(titles(menu), "Copy Image|Reset Size|Reveal in Finder|-|Close|Close All Pins");
    choose(menu, "Close All Pins"), choose(menu, "Reveal in Finder");
    CHECK(did() == std::vector{ close_all, reveal });
    Stage tiny([&](Ui & ui) { view.draw(ui); }, { 100, 80 }, kDark, 1);
    CHECK(tiny.find("Close") && !tiny.find("Copy Image"));
}
TEST("at most twelve pins, and only of real pictures") {
    Files f;
    Pins  pins(false);
    write_png(f.shots + "/a.png");
    for (int i = 0; i < 13; ++i) pins.open(f.shots + "/a.png");
    pins.open(f.shots + "/missing.png");
    CHECK(run_until([&] { return pins.count() == 12; }));
    settle();
    CHECK_EQ(pins.count(), 12uz);
    pins.close_all();
    CHECK_EQ(pins.count(), 0uz);
}
TEST("the pill at the top of the screen") {
    Toast toast(false);
    toast.progress("Capturing in 3s");
    const Size small = toast.size();
    CHECK(small.h == 44 && std::fmod(small.w, 2.f) == 0);
    toast.error("Could not start screen recording.");
    CHECK(toast.size().w > small.w);
    Stage stage([&](Ui & ui) { toast.draw(ui); }, toast.size(), kDark, 1);
    CHECK(stage.press("Close") && toast.text().empty());
    toast.progress(std::string(500, 'x')), stage.send({});
    CHECK(toast.size().w == 520 && !stage.find("Close"));
}

// --- From the shortcut to the file ------------------------------------------------------------------------------

struct CapturesTest : Files {
    bool                      windows, allowed = true;
    int                       asked   = 0, freezes = 0, changes = 0;
    std::vector<ShotTarget>   taken;                         // What the app took a picture of.
    Result<Picture>           shot = Picture{ checker(320, 200), 2 };
    Result<std::string>       read = std::string("Hello");
    std::vector<std::string>  notes, revealed;
    std::vector<FrozenScreen> frozen;
    std::optional<Later<int>> late;                          // The frozen pictures wait for this.
    NSPasteboard *            clipboard = clipboard_of_test();
    Permissions               permissions;
    Captures                  captures{ settings, permissions, system() };
    Subscription              on_note = captures.note.connect([this](const std::string & n) { notes.push_back(n); }), on_change = captures.changed.connect([this] { ++changes; });

    using Phase = Captures::Phase;
    CaptureSystem system() {
        return { .windows = windows,
                 .shoot   = [this](ShotTarget t, bool) -> Task<Result<Picture>> { co_return taken.push_back(t), shot; },
                 .freeze  = [this]() -> Task<std::vector<FrozenScreen>> {
                     ++freezes;
                     if (late) (void) co_await *late;
                     co_return frozen;
                 },
                 .read    = [this](Image) -> Task<Result<std::string>> { co_return read; },
                 .allowed = [this] { return allowed; },
                 .request = [this] { ++asked; },
                 .trash   = [](const std::string & path) { return remove_tree(path); },
                 .reveal  = [this](const std::string & path) { revealed.push_back(path); } };
    }
    explicit CapturesTest(bool real_windows = false) : windows(real_windows) { [clipboard clearContents]; }
    std::string noted() {
        const std::string all = notes | std::views::join_with('|') | std::ranges::to<std::string>();
        return notes.clear(), all;
    }
    // The user selects, and the app ends its work.
    void select(CaptureMode mode, const ShotTarget & target = { .display = 1, .area = { 10, 20, 100, 50 } }) {
        CHECK(captures.start(mode));
        captures.picked(Selection{ mode, target });
        CHECK(run_until([&] { return captures.phase() == Phase::idle; }));
    }
    std::vector<std::string> files() { return captures.store.list() | std::views::transform(&Capture::path) | std::ranges::to<std::vector>(); }
};

TEST("a screenshot becomes a file, the clipboard, and a card") {
    CapturesTest t;
    t.select(CaptureMode::area);
    CHECK(t.taken.size() == 1 && t.taken[0].area == Rect{ 10, 20, 100, 50 } && t.freezes == 1);
    const auto files = t.files();
    CHECK(files.size() == 1 && files[0].ends_with(".png") && load_picture(files[0])->pixels() == Size{ 320, 200 });
    CHECK(t.captures.thumbnails().paths() == files && t.noted().empty() && t.captures.last_error().empty());
    CHECK(has_file(t.clipboard) && has_picture(t.clipboard));
    CHECK(t.changes >= 3);
}
TEST("the settings select where a screenshot goes") {
    CapturesTest t;
    t.set([](Settings & s) { s.capture_save_file = false; });
    t.select(CaptureMode::window, { .display = 1, .window = 5 });
    CHECK(t.taken[0].window == 5 && t.files().empty() && t.captures.thumbnails().paths().empty());
    CHECK(!has_file(t.clipboard) && has_picture(t.clipboard));
    t.set([](Settings & s) { s.capture_save_file = true, s.capture_copy_file = false, s.capture_quick_access = false, s.capture_format = ImageFormat::jpeg; });
    [t.clipboard clearContents];
    t.select(CaptureMode::screen, { .display = 1 });
    CHECK(t.files().size() == 1 && t.files()[0].ends_with(".jpg") && t.captures.thumbnails().paths().empty() && t.clipboard.types.count == 0);
    t.set([](Settings & s) { s.capture_save_file = false; });
    CHECK(t.captures.start(CaptureMode::area));
    t.captures.picked(Selection{});
    CHECK(t.captures.phase() == Captures::Phase::idle && t.taken.size() == 2 && t.noted() == "Enable Save or Copy to capture screenshots.");
}
TEST("the screenshot shows the frozen screen") {
    CapturesTest t;
    t.frozen = { { 1, { 0, 0, 1200, 800 }, checker(2400, 1600, kRed, kCyan, 1) } };
    CHECK(t.captures.start(CaptureMode::area));
    CHECK(run_until([&] { return t.freezes == 1; }));
    t.captures.picked(Selection{ .target = { .display = 1, .area = { 10, 20, 100, 50 } } });
    CHECK(run_until([&] { return t.captures.phase() == Captures::Phase::idle; }));
    CHECK(t.taken.empty() && load_picture(t.files()[0])->pixels() == Size{ 200, 100 });
    // A window always needs its own picture.
    t.select(CaptureMode::window, { .display = 1, .window = 5 });
    CHECK_EQ(t.taken.size(), 1uz);
    // For a window and a movie, without the setting, and before a countdown, the user sees the living screen.
    t.freezes = 0;
    CHECK(t.captures.start(CaptureMode::record) && t.captures.start(CaptureMode::record) && t.freezes == 0);
    t.set([](Settings & s) { s.capture_freeze_screen = false; });
    CHECK(t.captures.start(CaptureMode::text) && t.captures.start(CaptureMode::text));
    t.set([](Settings & s) { s.capture_freeze_screen = true, s.capture_timer_seconds = 5; });
    CHECK(t.captures.start(CaptureMode::area) && t.captures.start(CaptureMode::area) && t.freezes == 0);
    CHECK(t.captures.start(CaptureMode::text) && t.freezes == 1);
}
TEST("the keys work before the picker opens") {
    CapturesTest t;
    t.late.emplace();
    CHECK(!t.captures.key(key::escape, 0) && !t.captures.key(key::space, 0));
    CHECK(t.captures.start(CaptureMode::area) && t.captures.key(key::space, 0) && !t.captures.key(key::a, 0));
    CHECK(t.captures.key(key::escape, 0) && t.captures.phase() == Captures::Phase::idle);
}
TEST("frozen pictures that are late change nothing") {
    CapturesTest t;
    t.late.emplace();
    CHECK(t.captures.start(CaptureMode::area) && t.captures.start(CaptureMode::area));  // The second start cancels.
    CHECK(t.captures.phase() == Captures::Phase::idle);
    const auto old = *t.late;
    t.late.emplace();
    CHECK(t.captures.start(CaptureMode::area));
    t.frozen = { { 1, { 0, 0, 1200, 800 }, checker(1200, 800) } };
    old.set(1);  // It belongs to the first picker.
    t.captures.picked(Selection{ .target = { .display = 1, .area = { 10, 20, 100, 50 } } });
    CHECK(run_until([&] { return t.captures.phase() == Captures::Phase::idle; }) && t.taken.size() == 1);
    t.late->set(1);
    settle();
    CHECK(t.captures.phase() == Captures::Phase::idle && t.files().size() == 1);
}
TEST("a capture does not start without the setting or the permission") {
    CapturesTest t;
    t.allowed = false;
    CHECK(!t.captures.start(CaptureMode::area) && t.asked == 1);
    CHECK_EQ(t.noted(), "Grant Screen Recording in System Settings to capture.");
    CHECK_EQ(t.captures.last_error(), "Grant Screen Recording in System Settings to capture.");
    t.allowed                 = true;
    t.captures.hooks.annotating = [] { return true; };
    CHECK(!t.captures.start(CaptureMode::area));
    t.captures.hooks.annotating = [] { return false; };
    t.set([](Settings & s) { s.capture_enabled = false; });
    CHECK(!t.captures.start(CaptureMode::area) && t.captures.phase() == Captures::Phase::idle);
}
TEST("the countdown begins after the selection") {
    CapturesTest t;
    t.set([](Settings & s) { s.capture_timer_seconds = 3; });
    const auto begin = [&] { return CHECK(t.captures.start(CaptureMode::area)), t.captures.picked(Selection{ .target = { .display = 1 } }), t.captures.phase() == Captures::Phase::countdown; };
    CHECK(begin() && t.captures.toast.text() == "Capturing in 3s");
    CHECK(!t.captures.key(key::space, 0) && t.captures.key(key::escape, 0) && t.captures.phase() == Captures::Phase::idle && t.captures.toast.text().empty());
    CHECK(begin() && t.captures.start(CaptureMode::window) && t.captures.phase() == Captures::Phase::idle);  // The shortcut again.
    t.set([](Settings & s) { s.capture_timer_seconds = 1; });
    CHECK(begin() && t.captures.toast.text() == "Capturing in 1s" && t.taken.empty());
    const auto start = Clock::now();
    CHECK(run_until([&] { return t.files().size() == 1; }) && Clock::now() - start > 900ms && t.taken.size() == 1 && t.captures.toast.text().empty());
    // An annotation began: the countdown takes no picture.
    CHECK(run_until([&] { return t.captures.phase() == Captures::Phase::idle; }) && begin());
    t.captures.hooks.annotating = [] { return true; };
    CHECK(run_until([&] { return t.captures.phase() == Captures::Phase::idle; }) && t.taken.size() == 1);
}
TEST("a start during the work waits, and a failure tells the user") {
    CapturesTest t;
    CHECK(t.captures.start(CaptureMode::area));
    t.captures.picked(Selection{ .target = { .display = 1 } });
    CHECK(t.captures.phase() == Captures::Phase::shooting && t.captures.start(CaptureMode::window) && t.captures.phase() == Captures::Phase::shooting);
    CHECK(run_until([&] { return t.captures.phase() == Captures::Phase::picking; }) && t.files().size() == 1);
    t.captures.cancel();
    t.shot = fail("no");
    t.select(CaptureMode::area);
    CHECK_EQ(t.noted(), "Screenshot capture failed.");
    // The folder is not a folder.
    t.shot = Picture{ checker(32, 32), 1 };
    CHECK(remove_tree(t.root + "/screenshots") && write_file(t.root + "/screenshots", "x"));
    t.select(CaptureMode::area);
    CHECK_EQ(t.noted(), "Screenshot capture failed.");
}
TEST("the text in an area goes to the clipboard") {
    CapturesTest t;
    const auto   text = [&](Result<std::string> r) { return t.read = std::move(r), t.select(CaptureMode::text), t.noted(); };
    CHECK_EQ(text("Größe\nzwei"), "Copied OCR text (10 chars)");
    CHECK_EQ(clipboard::text(), "Größe\nzwei");
    CHECK_EQ(text(std::string(70'000, 'x')), "Copied OCR text (65536 chars, truncated)");
    CHECK_EQ(text(" \n "), "No text found in selection.");
    CHECK_EQ(text(fail("no")), "Text recognition failed for selection.");
    t.shot = fail("no");
    CHECK_EQ(text("x"), "Could not capture screen area for OCR.");
    CHECK(t.captures.start(CaptureMode::text));
    t.allowed = false;  // The user took the permission away.
    t.captures.picked(Selection{ .mode = CaptureMode::text });
    CHECK(run_until([&] { return !t.notes.empty(); }) && t.asked == 1);
    CHECK_EQ(t.noted(), "Screen Recording permission required for OCR. Grant access in System Settings → Privacy & Security → Screen Recording.");
    CHECK(t.files().empty() && t.captures.thumbnails().paths().empty());
}
TEST("a recording belongs to another module") {
    CapturesTest             t;
    std::vector<Selection>   recorded;
    bool                     runs = false;
    auto &                   hooks = t.captures.hooks;
    hooks.record = [&](const Selection & s) { recorded.push_back(s), runs = true; }, hooks.recording = [&] { return runs; }, hooks.stop_recording = [&] { return std::exchange(runs, false); };
    CHECK(t.captures.start(CaptureMode::record));
    t.captures.picked(Selection{ CaptureMode::record, { .display = 2 }, true, false });
    CHECK(recorded.size() == 1 && recorded[0].target.display == 2 && recorded[0].mic && t.captures.phase() == Captures::Phase::idle);
    CHECK(!t.captures.start(CaptureMode::area) && runs && t.captures.start(CaptureMode::record) && !runs);  // Only its shortcut stops it.
    t.set([](Settings & s) { s.capture_record_save_file = s.capture_record_copy_file = s.capture_quick_access = false; });
    CHECK(t.captures.start(CaptureMode::record));
    t.captures.picked(Selection{ .mode = CaptureMode::record });
    CHECK(recorded.size() == 1 && t.noted() == "Enable Save, Copy, or Quick Access to record screen.");
    // A new movie.
    t.set([](Settings & s) { s.capture_record_copy_file = s.capture_quick_access = true; });
    CHECK(make_folders(t.movies) && write_file(t.movies + "/v.mp4", "x"));
    t.captures.add({ t.movies + "/v.mp4", CaptureKind::recording });
    CHECK(t.captures.thumbnails().paths() == std::vector{ t.movies + "/v.mp4" } && has_file(t.clipboard));
}
TEST("a second click deletes a capture, if the user wants a question") {
    CapturesTest t;
    t.select(CaptureMode::area);
    const std::string path  = t.files()[0];
    const auto        press = [&](ThumbnailAction a) { t.captures.thumbnails().action(a, { path }); };
    t.set([](Settings & s) { s.confirm_quick_access_delete = true; });
    t.captures.thumbnails().remove(path), press(ThumbnailAction::trash);
    CHECK(t.noted() == "Click delete again within 4 s to trash capture." && file_exists(path) && t.captures.thumbnails().paths().size() == 1);
    press(ThumbnailAction::trash);
    CHECK(t.noted() == "Moved capture to Trash" && !file_exists(path) && t.captures.thumbnails().paths().empty());
    // Without the question, the first click is enough. A file of the user is not ours.
    t.set([](Settings & s) { s.confirm_quick_access_delete = false; });
    CHECK(write_file(t.dir / "mine.png", "x").has_value());
    t.captures.trash(t.dir / "mine.png");
    CHECK(t.noted() == "Could not move capture to Trash" && file_exists(t.dir / "mine.png"));
}
TEST("each kind of file has its place to open") {
    CapturesTest t;
    std::string  movie;
    t.captures.hooks.edit_video = [&](const std::string & path) { movie = path; };
    write_png(t.shots + "/a.png"), write_png(t.shots + "/b.png");
    CHECK(make_folders(t.root + "/annotations/x.cexannotation") && write_file(t.shots + "/bad.png", "no picture"));
    t.captures.open("/none/v.MOV");
    t.captures.open(t.root + "/annotations/x.cexannotation");
    CHECK(movie == "/none/v.MOV" && t.revealed == std::vector{ t.root + "/annotations/x.cexannotation" });
    t.captures.open(t.shots + "/bad.png");  // The Finder shows what the editor cannot open.
    CHECK(run_until([&] { return t.revealed.size() == 2; }) && !t.captures.editor());

    t.captures.open(t.shots + "/a.png");
    CHECK(run_until([&] { return t.captures.editor() != nullptr; }));
    shot::Editor * const editor = t.captures.editor();
    editor->drawing().add({ .tool = Tool::step, .points = { { 9, 9 } }, .number = 1 });
    t.captures.open(t.shots + "/a.png");  // The marks that are not saved stay.
    settle();
    CHECK(t.captures.editor() == editor && editor->drawing().now().marks.size() == 1);
    t.captures.open(t.shots + "/b.png");
    CHECK(run_until([&] { return t.captures.editor()->path() == t.shots + "/b.png"; }));
    t.captures.editor()->close();
    CHECK(run_until([&] { return !t.captures.editor(); }));

    t.captures.copy(t.shots + "/a.png"), t.captures.copy(t.root + "/annotations/x.cexannotation"), t.captures.copy("/none/a.png");
    CHECK_EQ(t.noted(), "Copied capture to clipboard|Copied capture to clipboard|Could not copy capture to clipboard");
    CHECK_EQ(clipboard::text(), t.root + "/annotations/x.cexannotation");
}

// --- The page ---------------------------------------------------------------------------------------------------

struct PageTest {
    bool                      allowed = true, delivers = false;
    int                       asked = 0, freezes = 0, failed = 3;
    std::vector<std::string>  revealed, delivered, notes;
    std::vector<Capture>      annotations;
    Permissions               permissions;
    std::unique_ptr<Captures> captures;
    CapturesPane *            pane = nullptr;
    std::string               root;
    int64_t                   now = now_ms();
    TestWindow                w;
    Subscription              on_note = captures->note.connect([this](const std::string & n) { notes.push_back(n); });

    explicit PageTest(bool files = true, const TestLook & look = {})
        : w({ { Tab::captures, [this](TestWindow & t) {
                   auto p = std::make_unique<CapturesPane>(*captures, t.editor);
                   pane   = p.get();
                   return p;
               } } }, look, [&](TestWindow & t) { prepare(t, files); }) {}
    void prepare(TestWindow & t, bool files) {
        clipboard_of_test();
        root = t.dir / "captures";
        CHECK(t.settings.update([&](Settings & s) { s.capture_folder = root; }).has_value());
        captures = std::make_unique<Captures>(t.settings, permissions,
                                              CaptureSystem{ .windows = false,
                                                             .shoot   = [](ShotTarget, bool) -> Task<Result<Picture>> { co_return fail("a test"); },
                                                             .freeze  = [this]() -> Task<std::vector<FrozenScreen>> { co_return ++freezes, std::vector<FrozenScreen>(); },
                                                             .read    = [](Image) -> Task<Result<std::string>> { co_return ""; },
                                                             .allowed = [this] { return allowed; },
                                                             .request = [this] { ++asked; },
                                                             .trash   = [](const std::string & path) { return remove_tree(path); },
                                                             .reveal  = [this](const std::string & path) { revealed.push_back(path); } });
        auto & hooks            = captures->hooks;
        hooks.annotations       = [this] { return annotations; };
        hooks.deliver           = [this](const Capture & c) { delivered.push_back(c.title); };
        hooks.auto_delivery     = [this] { return delivers; };
        hooks.set_auto_delivery = [this](bool on) { delivers = on; };
        hooks.failed_deliveries = [this] { return failed; };
        hooks.retry_deliveries  = [this] { failed = 0; };
        if (!files) return;
        for (const auto & [name, age] : { std::pair("screenshots/first.png", 1), { "screenshots/second.png", 2 }, { "screen-recordings/movie.mp4", 3 } }) {
            const std::string path = root + "/" + name;
            CHECK(make_folders(folder_of(path)) && write_file(path, std::string(2048, 'x')));
            set_time(path, now - age * 60'000);
        }
        const std::string note = root + "/annotations/n.cexannotation";
        CHECK(make_folders(note).has_value());
        annotations = { { CaptureKind::annotation, note, "Fix padding", "4.0 s", 0, now - 90'000 } };
    }
    std::string rows() {
        std::string out;
        for (const AxNode & n : w.stage.ui().nodes())
            if (n.role == "row") out += (out.empty() ? "" : "|") + n.label;
        return out;
    }
    // Only the selected row has buttons while the pointer is somewhere else.
    std::string selected() {
        const AxNode * const button = w.stage.find("Move to Trash");
        for (const AxNode & n : w.stage.ui().nodes())
            if (button && n.role == "row" && n.rect.contains(button->rect.center())) return n.label;
        return {};
    }
    std::string noted() {
        const std::string all = notes | std::views::join_with('|') | std::ranges::to<std::string>();
        return notes.clear(), all;
    }
    // The sidebar and the other rows can have the same label, so these functions look only at one place.
    void press(std::string_view label, Rect place) {
        for (const AxNode & n : w.stage.ui().nodes())
            if (n.label == label && place.contains(n.rect.center())) return w.stage.click(n.rect.center());
        if (!CHECK(!"a control")) std::println("    no control \"{}\"", label);
    }
    void part(std::string_view label) { press(label, { size::sidebar, 0, size::window_w, size::header }), w.stage.pointer({ -9, -9 }); }
    void row(std::string_view name, std::string_view label) {
        const Rect r = w.stage.find(name)->rect;
        w.stage.pointer(r.center()), press(label, r), w.stage.pointer({ -9, -9 });
    }
    void press(std::initializer_list<std::string_view> labels) {
        for (const auto label : labels)
            if (!CHECK(w.stage.press(label))) std::println("    no control \"{}\"", label);
    }
    const Settings & s() { return *w.settings; }
};

TEST("the page shows all captures, and filters them") {
    PageTest t;
    CHECK_EQ(t.rows(), "first|Fix padding|second|movie");
    CHECK(t.w.stage.find("first")->value == "Screenshot · 2 KB" && t.w.stage.find("movie")->value == "Screen recording · 2 KB" && t.w.stage.find("Fix padding")->value == "Annotation · 4.0 s");
    for (const auto & [tab, rows] : { std::pair("Screenshots", "first|second"), { "Recordings", "movie" }, { "Annotations", "Fix padding" }, { "All", "first|Fix padding|second|movie" } }) {
        t.press({ tab });
        CHECK(t.rows() == rows && t.w.stage.find(tab)->value == "1");
    }
    // The list follows the folder.
    CHECK(write_file(t.root + "/screenshots/new.png", "x").has_value());
    t.press({ "Refresh" });
    CHECK_EQ(t.rows(), "new|first|Fix padding|second|movie");
    t.captures->trash(t.root + "/screenshots/new.png");
    t.w.stage.send({});
    CHECK_EQ(t.rows(), "first|Fix padding|second|movie");
}
TEST("the keys of the list") {
    PageTest       t;
    const auto     key = [&](KeyCode k, Mods mods = 0) { return t.w.stage.key(k, mods), t.selected(); };
    constexpr Mods kCmd = mod::left_cmd;
    CHECK_EQ(t.selected(), "first");
    CHECK(key(key::up) == "first" && key(key::down) == "Fix padding" && key(key::end) == "movie" && key(key::down) == "movie" && key(key::home) == "first" && key(key::page_down) == "movie" && key(key::page_up) == "first");
    // A selection that the filter hides does nothing: the first row takes its place.
    t.press({ "Annotations" });
    CHECK_EQ(t.selected(), "Fix padding");
    key(key::enter), key(key::c, kCmd);
    CHECK(t.revealed == std::vector{ t.annotations[0].path } && t.noted() == "Copied capture to clipboard");
    key(32, kCmd), key(key::backspace);  // ⌘U, and Delete without ⌘, do nothing.
    CHECK(t.noted().empty() && t.annotations.size() == 1);
    t.press({ "All" });
    CHECK_EQ(key(key::home), "first");
    CHECK_EQ(key(key::backspace, kCmd), "Fix padding");  // The next row is selected.
    CHECK(t.noted() == "Moved capture to Trash" && t.rows() == "Fix padding|second|movie");
    CHECK_EQ(key(key::down), "second");
    CHECK_EQ(key(key::forward_delete, kCmd), "movie");
    CHECK_EQ(t.rows(), "Fix padding|movie");
}
TEST("the buttons of a row") {
    PageTest t;
    CHECK(!t.w.stage.find("Send to Session"));
    t.row("Fix padding", "Copy"), t.row("Fix padding", "Reveal in Finder"), t.row("Fix padding", "Send to Session");
    CHECK(t.noted() == "Copied capture to clipboard" && t.revealed == std::vector{ t.annotations[0].path } && t.delivered == std::vector<std::string>{ "Fix padding" } && t.selected() == "Fix padding");
    std::string movie;
    t.captures->hooks.edit_video = [&](const std::string & path) { movie = path; };
    t.row("movie", "Open");
    CHECK_EQ(movie, t.root + "/screen-recordings/movie.mp4");
    movie.clear();
    t.press({ "movie" });  // A click on the row opens it too.
    CHECK(!movie.empty());
    t.row("second", "Move to Trash");
    CHECK(t.noted() == "Moved capture to Trash" && t.rows() == "first|Fix padding|movie");
}
TEST("a capture starts from the page") {
    PageTest t;
    for (const auto & [label, freezes] : { std::pair("Screenshot", 1), { "OCR", 1 }, { "Record", 0 }, { "Window", 0 }, { "Screen", 1 } }) {
        t.freezes = 0;
        t.press({ label });
        CHECK(t.captures->phase() == Captures::Phase::picking && t.freezes == freezes);
        t.captures->cancel();
    }
    bool annotates = false;
    t.captures->hooks.annotate = [&] { annotates = true; };
    t.press({ "Annotate" });
    CHECK(annotates);

    PageTest empty(false);
    CHECK(empty.rows().empty());
    for (const std::string_view label : { "Take Screenshot", "Record Screen" }) {
        empty.press({ label });
        CHECK(empty.captures->phase() == Captures::Phase::picking);
        empty.captures->cancel();
    }
}
TEST("the page asks for the permission while it is missing") {
    PageTest t;
    CHECK(!t.w.stage.find("Open Settings"));
    t.allowed = false;
    t.w.refresh(), t.w.refresh();
    t.press({ "Open Settings" });
    CHECK_EQ(t.asked, 1);
    t.allowed = true;
    t.w.refresh(), t.w.refresh();
    CHECK(!t.w.stage.find("Open Settings"));
}
TEST("the card of the router is above the list") {
    PageTest   t;
    const auto top = [&] { return t.w.stage.find("first")->rect.y; };
    const float before = top();
    t.pane->above_list = [](Column & c) { c.next(100); };
    t.w.refresh();
    CHECK(near(top(), before + 116, 0.01f));
    t.pane->above_list = [](Column &) {};
    t.w.refresh();
    CHECK(near(top(), before, 0.01f));
}
TEST("the switches and the values of the settings") {
    PageTest t(true, { .size = { size::window_w, 1500 } });
    t.part("Settings");
    CHECK(t.rows().empty() && !t.w.stage.find("Screenshot"));
    const std::pair<std::string_view, bool Settings::*> switches[] = { { "Enable captures", &Settings::capture_enabled }, { "Scale captures to 1x", &Settings::capture_scale_1x }, { "Copy to clipboard", &Settings::capture_copy_file },
        { "Save to disk", &Settings::capture_save_file }, { "Quick-access preview", &Settings::capture_quick_access }, { "Freeze screen", &Settings::capture_freeze_screen }, { "Record microphone", &Settings::capture_record_mic },
        { "Record system audio", &Settings::capture_record_sys_audio }, { "Copy recording file", &Settings::capture_record_copy_file }, { "Save recording file", &Settings::capture_record_save_file } };
    for (const auto & [label, value] : switches) {
        const bool before = t.s().*value;
        t.press({ label });
        CHECK(t.s().*value != before);
    }
    // Each press on a button goes to the next value, and from the last one to the first one.
    CHECK(!t.w.stage.find("90%"));
    t.press({ "Image format: JPEG", "90%", "100%", "70%", "80%" });
    CHECK(t.s().capture_format == ImageFormat::jpeg && t.s().capture_jpeg_quality == 90);
    t.press({ "Bottom Left", "Top Left", "Top Right", "Bottom Right" });
    CHECK(t.s().capture_stack_corner == Corner::bottom_left);
    t.press({ "Off", "3 s", "5 s" });
    CHECK_EQ(t.s().capture_timer_seconds, 10);
    t.press({ "10 s", "60 fps", "24 fps", "Native", "1080p", "1440p", "Video codec: HEVC" });
    CHECK(t.s().capture_timer_seconds == 0 && t.s().capture_frame_rate == 30 && t.s().capture_max_resolution == 2160 && t.s().capture_record_codec == VideoCodec::hevc);
    t.press({ "4K", "Image format: PNG" });
    CHECK(t.s().capture_max_resolution == 0 && !t.w.stage.find("90%"));
    // A value from a file that is not in the list.
    CHECK(t.w.settings.update([](Settings & s) { s.capture_max_resolution = 720, s.capture_frame_rate = 120, s.capture_timer_seconds = 7; }).has_value());
    t.w.refresh();
    t.press({ "720p", "120 fps", "7 s" });
    CHECK(t.s().capture_max_resolution == 1080 && t.s().capture_frame_rate == 30 && t.s().capture_timer_seconds == 3);
}
TEST("the shortcuts, the folder, and the router in the settings") {
    PageTest t(true, { .size = { size::window_w, 1500 } });
    t.part("Settings");
    const std::pair<std::string_view, std::optional<Binding> Settings::*> rows[] = { { "Area", &Settings::capture_area_hotkey }, { "Window", &Settings::capture_window_hotkey }, { "Screen", &Settings::capture_screen_hotkey },
        { "Capture text OCR", &Settings::capture_text_hotkey }, { "Record screen", &Settings::capture_record_hotkey }, { "Annotate screen", &Settings::capture_annotate_hotkey } };
    for (KeyCode k = key::a; const auto & [label, value] : rows) {
        t.press({ label });
        CHECK(t.w.stage.find("Press shortcut…"));
        t.w.keys.press(k, mod::left_cmd | mod::left_shift);
        CHECK((t.s().*value) && (t.s().*value)->key == k && !t.w.editor.recording());
        k = k == key::a ? key::s : KeyCode(k + 1);
    }
    t.press({ "Clear shortcut" });
    CHECK(!t.s().capture_area_hotkey && t.s().capture_window_hotkey);
    // The list closes the recording of a shortcut.
    t.press({ "Not set" });
    CHECK(t.w.editor.recording() == Slot::area);
    t.pane->show_list();
    t.w.stage.send({});
    CHECK(!t.w.editor.recording() && t.rows() == "first|Fix padding|second|movie");

    t.part("Settings");
    t.press({ "Reveal", "Auto-deliver annotations", "Retry" });
    CHECK(t.revealed == std::vector{ t.root } && t.delivers && t.failed == 0);
    // The keys of the list do nothing here.
    t.w.stage.key(key::enter), t.w.stage.key(key::backspace, mod::left_cmd);
    CHECK(t.noted().empty() && !t.captures->editor());
    t.part("Captures");
    CHECK_EQ(t.rows(), "first|Fix padding|second|movie");
}
TEST("a row loads its picture when it shows") {
    PageTest t(false);
    for (int i = 0; i < 30; ++i) write_png(std::format("{}/screenshots/{:02}.png", t.root, i), checker(200, 100, 0xff2020, 0xff2020)), set_time(std::format("{}/screenshots/{:02}.png", t.root, i), t.now - i * 1000);
    t.w.refresh();
    const auto red = [&](std::string_view row) {
        const Rect            r = t.w.stage.find(row)->rect;
        const auto            p = t.w.stage.pixels();
        return (p[size_t((r.y + 28) * 2) * size_t(size::window_w * 2) + size_t((r.x + 40) * 2)] & 0xffffff) == 0x2020ff;
    };
    CHECK(!red("00"));
    CHECK(run_until([&] { return t.w.stage.advance(0.02), red("00") && red("05"); }));
    // At the end of the list there are other rows.
    t.w.stage.key(key::end), t.w.stage.advance(2);
    CHECK(t.selected() == "29" && !t.w.stage.find("00"));
    CHECK(run_until([&] { return t.w.stage.advance(0.02), red("29"); }));
}
TEST("the quick find has the newest captures, or the ones with these words") {
    PageTest   t;
    const auto found = [&](std::string_view query) {
        std::string out;
        for (const Findable & f : t.pane->find(query)) out += (out.empty() ? "" : "|") + f.title;
        return out;
    };
    CHECK_EQ(found(""), "first.png|Fix padding|second.png|movie.mp4");
    CHECK(found("second") == "second.png" && found("fix pad") == "Fix padding" && found("recording") == "movie.mp4" && found("nothing").empty());
    t.pane->find("fix")[0].run();
    CHECK(t.revealed == std::vector{ t.annotations[0].path } && t.pane->find("movie")[0].detail == "Capture  Screen recording · 2 KB");
}

// --- Real windows -----------------------------------------------------------------------------------------------

// The windows of macOS. Nothing shows them, because these methods of AppKit do nothing during such a test.
struct HiddenMac {
    std::vector<std::pair<Method, IMP>> before;
    int                                 drags = 0;

    HiddenMac() {
        [NSApplication sharedApplication];
        for (NSString * kind in @[ @"CexWindow", @"CexPanel" ])
            for (const SEL s : { @selector(orderFrontRegardless), @selector(makeKeyAndOrderFront:), @selector(makeKeyWindow) }) replace(NSClassFromString(kind), s, ^(id) {});
        replace(NSApplication.class, @selector(activate), ^(id) {});
        replace(NSCursor.class, @selector(set), ^(id) {});
        replace(NSView.class, @selector(beginDraggingSessionWithItems:event:source:), ^id(id) { return ++drags, nil; });
    }
    ~HiddenMac() {
        for (const auto & [method, old] : before | std::views::reverse) method_setImplementation(method, old);
    }
    void replace(Class c, SEL s, id block) {
        const Method m = class_getInstanceMethod(c, s);
        before.emplace_back(m, method_setImplementation(m, imp_implementationWithBlock(block)));
    }

    static std::vector<NSWindow *> windows() {
        std::vector<NSWindow *> out;
        for (NSWindow * w in NSApp.windows)
            if ([w.contentView isKindOfClass:NSClassFromString(@"CexView")]) out.push_back(w);  // A closed one has no view.
        return out;
    }
    static Rect frame(NSWindow * w) {
        const NSRect f = w.frame;
        return { float(f.origin.x), float(NSMaxY(NSScreen.screens.firstObject.frame) - NSMaxY(f)), float(f.size.width), float(f.size.height) };
    }
    static void draw(NSWindow * w) {
        NSView * const v = w.contentView;
        [v cacheDisplayInRect:v.bounds toBitmapImageRep:[v bitmapImageRepForCachingDisplayInRect:v.bounds]];
        settle();
    }
    static NSEvent * mouse(NSWindow * w, NSEventType type, Point p) {
        return [NSEvent mouseEventWithType:type location:[w.contentView convertPoint:NSMakePoint(p.x, p.y) toView:nil] modifierFlags:0 timestamp:0 windowNumber:w.windowNumber context:nil eventNumber:0 clickCount:1 pressure:1];
    }
    static void drag(NSWindow * w, Point from, Point to) {
        NSView * const v = w.contentView;
        [v mouseMoved:mouse(w, NSEventTypeMouseMoved, from)], [v mouseDown:mouse(w, NSEventTypeLeftMouseDown, from)];
        if (from != to) [v mouseDragged:mouse(w, NSEventTypeLeftMouseDragged, to)];
        [v mouseUp:mouse(w, NSEventTypeLeftMouseUp, to)];
    }
    static void click(NSWindow * w, Point p) { drag(w, p, p); }
    static void key(NSWindow * w, KeyCode code, NSString * text, NSEventModifierFlags flags = 0) {
        NSEvent * const e = [NSEvent keyEventWithType:NSEventTypeKeyDown location:NSZeroPoint modifierFlags:flags timestamp:0 windowNumber:w.windowNumber context:nil characters:text charactersIgnoringModifiers:text isARepeat:NO keyCode:code];
        flags ? void([w.contentView performKeyEquivalent:e]) : [w.contentView keyDown:e];
    }
};

TEST("a selection in the windows of the picker") {
    const HiddenMac           mac;
    std::vector<FrozenScreen> frozen;
    for (const Screen & s : screens()) frozen.push_back({ s.id, s.frame, checker(int(s.frame.w), int(s.frame.h)) });
    if (frozen.empty()) return;
    std::optional<Selection> got;
    auto                     picker = std::make_unique<Picker>(Picker::Options{}, frozen);
    picker->done = [&](std::optional<Selection> s) { got = std::move(s), on_main([p = std::move(picker)] {}); };

    // Each screen has a window with its picture, and the overlay above it. Both cover the full screen.
    NSWindow * overlay = nil;
    CHECK_EQ(mac.windows().size(), 2 * frozen.size());
    for (NSWindow * w : mac.windows()) {
        CHECK(w.level == NSScreenSaverWindowLevel && w.sharingType == NSWindowSharingNone && w.canBecomeKeyWindow == !w.ignoresMouseEvents);
        CHECK((w.contentView.layer.sublayers.firstObject.contents != nil) == w.ignoresMouseEvents);
        CHECK(std::ranges::contains(frozen, mac.frame(w), &FrozenScreen::frame));
        if (!w.ignoresMouseEvents && mac.frame(w) == frozen[0].frame) overlay = w;
        mac.draw(w);
    }
    mac.drag(overlay, { 400, 300 }, { 700, 500 }), overlay = nil;
    CHECK(got && got->target.display == frozen[0].display && got->target.area == Rect{ 400, 300, 300, 200 });
    CHECK(run_until([&] { return mac.windows().empty(); }));
}
TEST("the windows of the cards, the pins, and the pill") {
    const HiddenMac   mac;
    Files             f;
    const std::string one = f.shots + "/one.png", two = f.shots + "/two.png";
    write_png(one, checker(400, 300)), write_png(two);
    std::vector<ThumbnailAction> actions;
    {
        ThumbnailStack stack(f.settings);
        stack.action  = [&](ThumbnailAction a, const Thumbnail &) { actions.push_back(a); };
        const auto at = [&](size_t i) -> NSWindow * {
            for (NSWindow * w : mac.windows())
                if (near(mac.frame(w), thumbnail_frame(screen_at(mac.frame(w).center()).visible, f.settings->capture_stack_corner, i))) return w;
            return nil;
        };
        stack.push({ one }), stack.push({ two });
        CHECK(run_until([&] { return at(0) && at(1); }));  // They slide to their places.
        mac.draw(at(0));
        mac.drag(at(0), { 150, 120 }, { 190, 130 });
        CHECK(mac.drags == 1 && actions.empty());
        mac.click(at(0), { 24, 24 });  // "Dismiss" closes the window that sends the event.
        CHECK(run_until([&] { return mac.windows().size() == 1 && at(0); }) && actions == std::vector{ ThumbnailAction::dismiss });
    }
    CHECK(mac.windows().empty());

    Pins pins;
    pins.open(one);
    CHECK(run_until([&] { return pins.count() == 1; }) && mac.windows().size() == 1);
    const Rect small = mac.frame(mac.windows()[0]);
    mac.key(mac.windows()[0], 0, @"=");
    CHECK(mac.frame(mac.windows()[0]).w > small.w * 1.05f && near(mac.frame(mac.windows()[0]).center(), small.center()));
    mac.key(mac.windows()[0], key::escape, @"\e");
    CHECK(pins.count() == 0 && run_until([&] { return mac.windows().empty(); }));

    Toast toast;
    toast.progress("Capturing in 3s");
    CHECK(mac.windows().size() == 1 && mac.windows()[0].ignoresMouseEvents);
    toast.error("Screenshot capture failed.");
    mac.draw(mac.windows()[0]);
    mac.click(mac.windows()[0], { toast.size().w - 22, 22 });
    CHECK(toast.text().empty() && run_until([&] { return mac.windows().empty(); }));
}
TEST("a text in the window of the editor") {
    const HiddenMac   mac;
    Files             f;
    const std::string path = f.shots + "/one.png";
    write_png(path, checker(800, 500));
    auto editor    = std::make_unique<shot::Editor>(f.settings, path, *load_picture(path), 1);
    editor->closed = [&] { on_main([e = std::move(editor)] {}); };
    NSWindow * w   = mac.windows().at(0);
    CHECK(w.canBecomeKeyWindow && w.styleMask == NSWindowStyleMaskResizable);
    mac.draw(w);

    editor->drawing().pick(Tool::text);
    mac.click(w, { 420.5f, 460.3f }), mac.draw(w);
    NSScrollView * const scroll = w.contentView.subviews.lastObject;  // The text view of macOS.
    if (!CHECK([scroll isKindOfClass:NSScrollView.class] && !scroll.hidden)) return;
    NSTextView * const text = scroll.documentView;
    [text insertText:@"Hello Wörld" replacementRange:NSMakeRange(0, 0)], mac.draw(w);
    CHECK(!scroll.hidden && near(Point{ float(scroll.frame.origin.x), float(scroll.frame.origin.y) }, { 420.5f, 460.3f }) && scroll.frame.size.width > 96);
    [text doCommandBySelector:@selector(insertNewline:)];
    CHECK(editor->drawing().now().marks.size() == 1 && editor->drawing().now().marks[0]->text == "Hello Wörld");
    CHECK(!scroll.superview && w.firstResponder == w.contentView);
    mac.key(w, key::w, @"w", NSEventModifierFlagCommand), w = nil;
    CHECK(run_until([&] { return !editor && mac.windows().empty(); }));
}

TEST("from the shortcut to the editor, in real windows") {
    const HiddenMac mac;
    CapturesTest    t(true);
    for (const Screen & s : screens()) t.frozen.push_back({ s.id, s.frame, checker(int(s.frame.w), int(s.frame.h)) });
    if (t.frozen.empty()) return;
    CHECK(t.captures.start(CaptureMode::area) && run_until([&] { return mac.windows().size() == 2 * t.frozen.size(); }));
    for (NSWindow * w : mac.windows())
        if (!w.ignoresMouseEvents && mac.frame(w) == t.frozen[0].frame) mac.drag(w, { 400, 300 }, { 700, 500 });
    CHECK(run_until([&] { return t.captures.phase() == Captures::Phase::idle && mac.windows().size() == 1; }));  // The card.
    CHECK(t.taken.empty() && t.files().size() == 1 && load_picture(t.files()[0])->pixels() == Size{ 300, 200 });

    NSWindow * const card = mac.windows()[0];
    mac.draw(card), mac.click(card, { 102, 94 });
    CHECK(run_until([&] { return t.captures.editor(); }) && mac.windows().size() == 2);
    for (NSWindow * w : mac.windows())
        if (w != card) CHECK([w.title isEqualToString:@(file_name(t.files()[0]).data())]), mac.draw(w), mac.key(w, key::w, @"w", NSEventModifierFlagCommand);
    CHECK(run_until([&] { return !t.captures.editor() && mac.windows().size() == 1; }));
}

TEST("pictures of the page for a comparison with Hex 4") {
    if (environment("CEX_PICTURES").empty()) return;
    for (const bool dark : { true, false }) {
        PageTest t(true, { .dark = dark });
        t.w.picture(dark ? "captures-dark" : "captures-light");
        t.part("Settings");
        t.w.picture(dark ? "captures-settings-dark" : "captures-settings-light");
    }
}

}  // namespace
}  // namespace cex
