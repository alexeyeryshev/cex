#include "hud/hud.hpp"

#include "check.hpp"
#include "fake_hud.hpp"
#include "hud/curves.hpp"
#include "hud/renderer.hpp"
#include "hud/waveform.hpp"

#include "base/cf.hpp"

#import <CoreGraphics/CoreGraphics.h>
#include <ranges>

namespace cex {
using ui::Point, ui::Rect;
using Phase  = DictationStatus::Phase;
using Button = hud::Controls::Button;
using Kind   = hud::Controls::Recording;

namespace {

constexpr float kFrame = 1 / 120.f;
constexpr auto  kMotions = std::views::iota(0, int(HudMotion::quiet) + 1) | std::views::transform([](int i) { return HudMotion(i); });

struct Rig {
    TempFolder    dir;
    SettingsStore settings{ dir / "settings.json" };
    bool          streams = false;
    FakeHud *     host    = new FakeHud;
    Hud           hud{ settings, [this] { return streams; }, std::unique_ptr<hud::Host>(host) };
    double        time = 0;
    int           cancelled = 0, locked = 0, finished = 0, previews = 0;
    Subscription  a = hud.cancel.connect([this] { ++cancelled; }), b = hud.lock.connect([this] { ++locked; }), c = hud.finish.connect([this] { ++finished; });
    Subscription  d = hud.preview_changed.connect([this] { ++previews; });
    ui::Stage     stage{ [this](ui::Ui & ui) { host->buttons(ui); }, hud::kWindow, ui::make_theme(true, false) };

    // The display shows frames only while the window shows.
    void run(float seconds) {
        for (; seconds > 0; seconds -= kFrame, time += kFrame)
            if (hud.visible()) host->frame(time);
    }
    void say(float rms) {
        std::vector<float> pcm(320, rms);
        hud.level({ .pcm = pcm, .rms = rms });
    }
    // Moves the pointer to a place in the window.
    void point(Point p) { host->at = { host->window.x + p.x, host->window.y + p.y }; }
};

// The pill in the middle of an area of 588 × 120.
struct Pill {
    hud::Indicator      it;
    hud::Indicator::Now now;
    bool                step(float dt = kFrame) { return it.step(dt, now, { 294, 82 }); }
    void run(float seconds) {
        for (; seconds > 0; seconds -= kFrame) step();
    }
};

}  // namespace

// --- Motion --------------------------------------------------------------------------------------------------------

TEST("each motion shows something in the first frame and ends") {
    for (const HudMotion m : kMotions)
        for (const bool words : { false, true })
            for (const bool work : { false, true }) {
                Pill p;
                p.it.look = { .motion = m, .words = words };
                p.now     = { .mode = hud::Mode::listening, .level = 0.5f, .text = "one two three" };
                CHECK(p.step());
                CHECK(p.it.alpha() > 0.02f);  // macOS can stop the frames of a window that nobody sees.
                CHECK(p.it.pill().w >= 20 && p.it.pill().w <= 200);
                p.run(1);
                CHECK(p.it.alpha() > 0.999f);
                CHECK(std::abs(p.it.pill().center().x - 294) < 0.01f);
                if (!words) CHECK(std::abs(p.it.pill().w - hud::Oscilloscope::kWidth) < 1);
                if (work) p.now.mode = hud::Mode::processing, p.run(0.8f);
                p.now.mode = hud::Mode::hidden;
                int frames = 0;
                while (p.step() && frames < 200) ++frames;
                CHECK(frames > 10 && frames < 60);
                CHECK(p.it.alpha() <= 0.004f);
                CHECK(!p.step());
            }
}

TEST("the motion is the same at each frame rate") {
    hud::Oscilloscope a, b;
    a.preset = b.preset = HudMotion::quiet;
    for (int i = 0; i < 12; ++i) a.step(1 / 60.f, hud::Mode::listening, 0.35f);
    for (int i = 0; i < 24; ++i) b.step(1 / 120.f, hud::Mode::listening, 0.35f);
    CHECK(std::abs(a.state().energy - b.state().energy) < 0.001f);
    CHECK(std::abs(a.beam(0, 10).y - b.beam(0, 10).y) < 0.01f);
    CHECK(a.dots()[0][4].light < a.dots()[21][4].light);  // The ends are darker.
}

TEST("the pill keeps the width and the color of the processing while it leaves") {
    hud::Oscilloscope s;
    s.preset       = HudMotion::quiet;
    const auto run = [&](hud::Mode m, int frames, float dt = kFrame) {
        bool moves = true;
        while (frames--) moves = s.step(dt, m, 0.2f);
        return moves;
    };
    run(hud::Mode::listening, 24), run(hud::Mode::processing, 120);
    const float width = s.state().width, color = s.state().work;
    CHECK(std::abs(width - 76) < 0.5f && color > 0.5f);
    for (int i = 0; i < 6; ++i) {
        run(hud::Mode::hidden, 1);
        CHECK(s.state().width <= width + 0.5f && std::abs(s.state().work - color) < 0.001f);
    }
    CHECK(!run(hud::Mode::hidden, 240, 1 / 60.f));
    CHECK_EQ(s.state().opacity, 0.f);
    run(hud::Mode::listening, 1);
    CHECK(std::abs(s.state().width - hud::Oscilloscope::kWidth) < 0.5f && s.state().work < 0.01f);
}

TEST("the loudness of a quiet and of a loud microphone moves the wave equally") {
    const auto level = [](float gain) {
        hud::Loudness l;
        float         out = 0;
        for (int i = 0; i < 400; ++i) out = std::max(l.step((i % 20 < 12 ? 0.03f : 0.0002f) * gain, 0.02f), i > 350 ? out : 0);
        return out;
    };
    CHECK(level(1) > 0.9f);
    CHECK(std::abs(level(1) - level(0.25f)) < 0.05f);
    CHECK_EQ(hud::Loudness().step(0.0003f, 0.02f), 0.f);
}

// --- Words ---------------------------------------------------------------------------------------------------------

TEST("the words of a recording never change, and only the last one grows") {
    hud::Words w;
    const auto width = [&] {
        for (int i = 0; i < 240; ++i) w.step(kFrame);
        return w.width(1e4f);
    };
    CHECK_EQ(w.width(420), hud::Words::kHeight);
    w.set("okay some");
    const float some = width();
    CHECK(some > hud::Words::kHeight);
    w.set("Okay, something");  // The model changes its mind about the first word, and continues the second one.
    const float something = width();
    CHECK(something > some);
    w.set("okay");  // A shorter text is an error of the model.
    CHECK_EQ(width(), something);
    w.set("okay something else.");
    CHECK(width() > something);
    CHECK_EQ(w.width(100), 100.f);
    w.set(" ");
    CHECK(w.empty());
    CHECK_EQ(w.width(420), hud::Words::kHeight);
}

TEST("the words of a preview come one after the other") {
    CHECK_EQ(hud::demo_words(0.9f), "");
    CHECK_EQ(hud::demo_words(1), "Let's");
    CHECK_EQ(hud::demo_words(1.3f), "Let's ship");
    CHECK(hud::demo_words(7.1f).ends_with("the team."));
    CHECK_EQ(hud::demo_words(7.3f), "");
    CHECK_EQ(hud::demo_words(8.4f + 1.3f), "Let's ship");
}

TEST("a long line stays inside its limit and closes to a circle") {
    Pill p;
    p.it.look = { .max_width = 320, .words = true };
    p.now     = { .mode = hud::Mode::listening, .text = "a sentence with many words that is much longer than the pill can show at one time" };
    p.run(2);
    CHECK_EQ(p.it.pill().w, 320.f);
    p.now.text = "";
    p.run(0.1f);
    CHECK(p.it.pill().w < 320 && p.it.pill().w > 100);
    p.run(1.5f);
    CHECK_EQ(p.it.pill().w, hud::Words::kHeight);

    // The pill leaves without a large change of its shape.
    p.now.text = "a sentence with many words that is much longer than the pill can show at one time";
    p.run(2);
    p.now.mode = hud::Mode::hidden;
    float w = 1e4f, h = 1e4f;
    while (p.step()) w = std::min(w, p.it.pill().w), h = std::min(h, p.it.pill().h);
    CHECK(w >= 304 && h >= 35);
}

TEST("the light of the rim starts fast, waits, and goes to the first word") {
    for (const float hz : { 60.f, 120.f }) {
        hud::RimLight                  rim;
        const hud::Oscilloscope::State quiet{ .mode = hud::Mode::listening };
        const ui::Size                 circle{ 38, 38 }, pill{ 200, 38 };
        const auto run = [&](float seconds, float level, bool words) {
            const float before = rim.glow(circle, quiet).angle;
            for (int i = 0; i < int(seconds * hz); ++i) rim.step(1 / hz, level, quiet, words);
            return hud::wrap(rim.glow(circle, quiet).angle - before, hud::kTurn);
        };
        CHECK(run(0.05f, 0, false) > 0.9f);  // More than 19 radians in a second.
        run(0.5f, 0, false);
        CHECK(run(0.1f, 0, false) < 0.5f);
        CHECK(rim.glow(circle, quiet).voice < 0.01f);
        run(0.17f, 1, false);
        CHECK(rim.glow(circle, quiet).voice > 0.95f);
        run(1, 0.8f, true);
        CHECK(rim.glow(pill, quiet).dock > 0.99f);
        rim.launch();
        CHECK_EQ(rim.glow(pill, quiet).dock, 0.f);
    }
}

// --- Buttons -------------------------------------------------------------------------------------------------------

TEST("the pill opens around the pointer, and the button stays there while words come") {
    const Point center{ 294, 82 };
    for (const float side : { -1.f, 1.f }) {
        const auto    circle = [&](float w) { return Rect{ center.x, center.y, 0, 0 }.centered({ w, 38 }); };
        hud::Controls c;
        for (int i = 0; i < 60; ++i) c.step(kFrame, circle(38), true, Kind::held, center);
        const Point  p{ center.x + side * 34, center.y };
        const Button button = side < 0 ? Button::cancel : Button::lock;
        CHECK(c.at(center) == Button::none);  // A click on the words goes to the window below.
        CHECK(c.at(p) == button);
        Rect pill;
        for (int i = 0; i < 96; ++i) {
            c.step(kFrame, pill = circle(40 + 4 * float(i)), true, Kind::held, p);
            CHECK(std::abs(p.x - (side < 0 ? c.pill().x + 19 : c.pill().right() - 19)) < 0.05f);
            CHECK(c.at(p) == button);
            const Rect lane = c.lane(pill);
            CHECK(lane.x >= c.pill().x + 33 && lane.right() <= c.pill().right() - 33);
        }
        CHECK(c.lane(pill).w >= 131);
        for (int i = 0; i < 100; ++i) c.step(kFrame, pill, true, Kind::held, { 12, 6 });
        CHECK(c.pill() == pill && !c.open() && c.at(p) == Button::none);
    }
}

TEST("the widest pill stays inside the window with open buttons") {
    hud::Controls c;
    const Rect    pill{ (hud::kWindow.w - 492) / 2, 19, 492, 38 };
    for (int i = 0; i < 60; ++i) c.step(kFrame, pill, true, Kind::held, { pill.x + 8, 38 });
    CHECK(c.pill().x >= 14 && c.pill().right() <= hud::kWindow.w - 14);
    CHECK(c.at({ c.pill().x + 19, 38 }) == Button::cancel);
    for (int i = 0; i < 40; ++i) c.step(kFrame, pill, true, Kind::hands_free, { -1, -1 });
    CHECK(c.at({ c.pill().right() - 19, 38 }) == Button::finish);
}

TEST("a click on the lock continues the recording, and a second click does nothing") {
    Rig r;
    r.hud.show({ .phase = Phase::listening });
    r.run(0.3f);
    const Point center = r.host->pill.center();
    r.point(center);
    r.run(0.3f);
    CHECK(!r.hud.has_pointer() && !r.host->clicks);
    const Point lock{ r.host->pill.right() - 14, center.y };
    r.point(lock);
    r.run(0.1f);
    CHECK(r.hud.has_pointer() && r.host->clicks);

    // The button acts when it goes down.
    r.stage.pointer(lock);
    r.stage.send({ .kind = ui::Event::Kind::down, .at = lock });
    CHECK_EQ(r.locked, 1);
    CHECK(r.host->taps == std::vector{ hud::Haptic::generic });
    r.hud.show({ .phase = Phase::listening, .hands_free = true });
    r.stage.send({ .kind = ui::Event::Kind::up, .at = lock });
    r.stage.click(lock);
    CHECK_EQ(r.finished, 0);
    r.run(0.4f);
    r.stage.click(lock);
    CHECK_EQ(r.finished, 1);

    // The user changes the mind and releases the button somewhere else.
    const Point cancel{ r.host->pill.x + 14, center.y };
    r.stage.send({ .kind = ui::Event::Kind::down, .at = cancel });
    r.stage.send({ .kind = ui::Event::Kind::move, .at = center });
    r.stage.send({ .kind = ui::Event::Kind::up, .at = center });
    CHECK_EQ(r.cancelled, 0);
    r.stage.click(cancel);
    CHECK_EQ(r.cancelled, 1);

    r.hud.show({ .phase = Phase::transcribing });
    r.run(0.1f);
    CHECK(!r.hud.has_pointer() && !r.host->clicks);
    r.stage.click(cancel);
    CHECK_EQ(r.cancelled, 1);
}

TEST("the buttons open by themselves only after a lock") {
    for (const auto press : { Press::hold, Press::tap }) {
        Rig r;
        CHECK(r.settings.update([&](Settings & s) { s.hotkey.press = press; }).has_value());
        r.hud.show({ .phase = Phase::listening, .hands_free = true });
        r.run(0.5f);
        const bool open = r.host->pill.w > hud::Oscilloscope::kWidth + 40;
        CHECK_EQ(open, press == Press::hold);
        r.point(r.host->pill.center());
        r.run(0.5f);
        r.stage.send({});  // The window makes the list of its buttons before a frame.
        CHECK(r.stage.press("Finish"));
        CHECK_EQ(r.finished, 1);
    }
}

// --- The place on the screen ---------------------------------------------------------------------------------------

TEST("the place depends on the notch and on the setting") {
    const auto at = [](HudAnchor a, const ui::Screen & s) { return hud::place(a, s); };
    for (const HudAnchor a : { HudAnchor::automatic, HudAnchor::notch }) {
        const auto p = at(a, kLaptop);
        CHECK(!p.at_bottom);
        CHECK_EQ(p.window.y, 36.f);  // Under the camera, next to the menu bar.
        CHECK_EQ(p.window.x, 462.f);
        CHECK_EQ(p.pill(28).y, 38.f);
    }
    const auto automatic = at(HudAnchor::automatic, kLarge);
    CHECK(automatic.at_bottom);
    CHECK_EQ(automatic.window.y, 1440.f - 120 - 12);
    CHECK_EQ(automatic.window.x, 1512.f + (2560 - 588) / 2);
    CHECK_EQ(automatic.pill(28).y, 82.f);
    CHECK(at(HudAnchor::notch, kLarge).window == at(HudAnchor::top, kLarge).window);
    CHECK_EQ(at(HudAnchor::top, kLarge).window.y, 25.f + 12);
    CHECK_EQ(at(HudAnchor::bottom, kLaptop).window.y, 938.f - 120 - 12);
    const ui::Screen tiny{ .frame = { 0, 0, 400, 100 }, .visible = { 0, 0, 400, 100 } };
    CHECK(at(HudAnchor::bottom, tiny).window.x == 0 && at(HudAnchor::bottom, tiny).window.y == 0);
}

TEST("the HUD follows the pointer to another screen after 120 ms") {
    const Point         first{ 100, 100 }, second{ 2000, 100 }, third{ -300, 100 };
    hud::FollowedScreen s;
    s.start(kLaptop);
    const auto stays = [&](Point p, float ms) { return !s.step(p, ms / 1000, fake_screen_at); };
    CHECK(stays(first, 500) && stays(second, 8) && stays(second, 60) && stays(second, 59));
    CHECK(!stays(second, 1));
    CHECK_EQ(s.now().id, kLarge.id);

    // A short visit does not count, and each screen starts a new time.
    CHECK(stays(first, 8) && stays(first, 100) && stays(second, 8) && stays(first, 30) && stays(first, 100));
    CHECK(!stays(first, 20));
    CHECK(stays(second, 8) && stays(second, 80) && stays(third, 8) && stays(third, 119));
    CHECK(!stays(third, 1));
    CHECK_EQ(s.now().id, kLeft.id);
}

// --- The dictation -------------------------------------------------------------------------------------------------

TEST("nothing exists before the first dictation, and the HUD leaves after it") {
    Rig r;
    r.hud.show({});
    r.run(1);
    CHECK(r.host->placed == 0 && r.host->drawn == 0 && !r.hud.visible());

    r.hud.show({ .phase = Phase::listening });
    CHECK(r.hud.visible());
    CHECK(r.host->placed == 1 && r.host->drawn == 1 && r.host->shown == 1);  // Before the next frame of the display.
    CHECK(r.host->window == hud::place(HudAnchor::automatic, kLaptop).window);
    r.say(0.2f);
    r.run(1);
    CHECK(r.host->alpha > 0.999f);
    r.hud.show({ .phase = Phase::transcribing });
    r.run(0.5f);
    CHECK(r.host->pill.w < 80);
    r.hud.show({});
    r.run(1);
    CHECK(!r.hud.visible() && r.host->hidden == 1);
    const int drawn = r.host->drawn;
    r.run(1);
    CHECK_EQ(r.host->drawn, drawn);

    r.host->at = { 2000, 100 };
    r.hud.show({ .phase = Phase::listening });
    CHECK(r.host->window == hud::place(HudAnchor::automatic, kLarge).window);
    CHECK_EQ(r.host->shown, 2);
}

TEST("a hidden HUD shows only errors") {
    Rig r;
    CHECK(r.settings.update([](Settings & s) { s.hud_visible = false; }).has_value());
    r.hud.show({ .phase = Phase::listening });
    r.hud.show({ .phase = Phase::transcribing });
    CHECK(!r.hud.visible());
    r.hud.show({ .phase = Phase::error, .message = "Microphone access required" });
    CHECK(r.hud.visible());
    CHECK(r.host->said == std::vector<std::string>{ "Microphone access required" });
    r.hud.show({});
    r.run(1);
    CHECK(!r.hud.visible());

    // The switch acts during a recording too.
    r.hud.show({ .phase = Phase::listening });
    CHECK(r.settings.update([](Settings & s) { s.hud_visible = true; }).has_value());
    CHECK(r.hud.visible());
}

TEST("Live Words needs a model that streams") {
    Rig r;
    r.hud.show({ .phase = Phase::listening, .live_text = "hello world" });
    CHECK(!r.host->words);
    r.hud.show({}), r.run(1);
    r.streams = true;
    r.hud.show({ .phase = Phase::listening, .live_text = "hello world" });
    r.run(1);
    CHECK(r.host->words && r.host->glass.tint == 0.44f);
    CHECK(r.host->pill.w > 100 && r.host->pill.h == hud::Words::kHeight);
    CHECK(r.settings.update([](Settings & s) { s.live_preview = false; }).has_value());
    r.run(0.1f);
    CHECK(!r.host->words);
}

TEST("a preview ends after some seconds or with a dictation") {
    Rig r;
    CHECK(r.settings.update([](Settings & s) { s.hud_visible = false, s.live_preview = true; }).has_value());
    r.hud.preview(hud::Mode::listening);
    CHECK(r.hud.visible() && r.hud.previews() && r.previews == 1);
    r.run(3);
    CHECK(r.host->words && r.host->pill.w > 200);  // The text of the preview needs no model.
    r.point(r.host->pill.center());
    r.run(0.5f);
    CHECK(!r.stage.press("Cancel"));
    r.run(2.8f);
    CHECK(r.hud.previews());
    r.run(0.3f);
    CHECK(!r.hud.previews() && r.previews == 2);
    CHECK(r.host->words);  // The pill leaves as it is.
    r.run(1);
    CHECK(!r.hud.visible());

    r.hud.preview(hud::Mode::processing);
    r.hud.show({ .phase = Phase::error, .message = "x" });
    CHECK(!r.hud.previews() && r.previews == 4);
    r.hud.show({});
    r.hud.preview(hud::Mode::listening);
    r.hud.preview(hud::Mode::hidden);
    CHECK(!r.hud.previews() && r.previews == 6);
}

TEST("the HUD moves at once when its place changes") {
    Rig r;
    r.hud.show({ .phase = Phase::listening });
    CHECK(r.settings.update([](Settings & s) { s.anchor = HudAnchor::bottom; }).has_value());
    CHECK(r.host->window == hud::place(HudAnchor::bottom, kLaptop).window);
    r.host->at = { 2000, 100 };
    r.run(0.1f);
    CHECK(r.host->window == hud::place(HudAnchor::bottom, kLaptop).window);
    r.run(0.1f);
    CHECK(r.host->window == hud::place(HudAnchor::bottom, kLarge).window);
    r.host->at = { 100, 100 };
    r.host->screens_changed();
    CHECK(r.host->window == hud::place(HudAnchor::bottom, kLaptop).window);
}

TEST("a pill that gets no frames does not stay") {
    Rig normal, asleep, again;
    for (Rig * r : { &normal, &asleep, &again }) r->hud.show({ .phase = Phase::listening, .hands_free = true });
    const Rect first = asleep.host->pill;
    for (Rig * r : { &normal, &asleep, &again }) {
        r->run(0.5f);
        r->point({ r->host->pill.x + 10, r->host->pill.center().y });
        r->run(0.1f);
        CHECK(r->hud.has_pointer());
        r->hud.show({});
    }
    normal.run(1);
    again.hud.show({ .phase = Phase::listening });
    CHECK(asleep.hud.visible());
    CHECK(run_until([&] { return !asleep.hud.visible(); }, 3));
    run_until([] { return false; }, 0.05);
    CHECK_EQ(asleep.host->hidden, 1);
    CHECK(!asleep.hud.has_pointer() && !asleep.host->clicks);
    CHECK_EQ(normal.host->hidden, 1);
    CHECK_EQ(again.host->hidden, 0);  // The next dictation needs the pill.
    CHECK(again.hud.visible());

    asleep.hud.show({ .phase = Phase::listening, .hands_free = true });  // Nothing of the last dictation shows.
    CHECK(asleep.host->pill == first);
    CHECK_EQ(asleep.host->shown, 2);
}

TEST("the trackpad taps only with the setting") {
    Rig r;
    r.hud.tap(Cue::start), r.hud.tap(Cue::stop), r.hud.tap(Cue::done), r.hud.tap(Cue::cancel), r.hud.tap(Cue::error);
    CHECK(r.host->taps == std::vector{ hud::Haptic::alignment, hud::Haptic::level_change, hud::Haptic::generic });
    CHECK(r.settings.update([](Settings & s) { s.haptics = false; }).has_value());
    r.hud.tap(Cue::done);
    CHECK_EQ(r.host->taps.size(), 3u);
}

TEST("the glass has a name for each material") {
    Rig r;
    CHECK(r.hud.material("crystal"));
    CHECK(!r.hud.material("wood"));
    r.hud.show({ .phase = Phase::listening });
    CHECK(r.host->glass == hud::Material{ .clear = true, .tint = 0 });
}

// --- The picture ---------------------------------------------------------------------------------------------------

namespace {
struct Pixels {
    std::vector<uint8_t> data;
    int                  w = 0, h = 0;
    explicit Pixels(const ui::Image & i) : w(int(CGImageGetWidth(i.cg()))), h(int(CGImageGetHeight(i.cg()))) {
        const Cf<CFDataRef> bytes(CGDataProviderCopyData(CGImageGetDataProvider(i.cg())));
        data.assign(CFDataGetBytePtr(bytes.get()), CFDataGetBytePtr(bytes.get()) + CFDataGetLength(bytes.get()));
    }
    // The strongest channel in an area, 0 to 255. `alpha` reads the alpha.
    [[nodiscard]] int strongest(Rect r, bool alpha = false) const {
        int out = 0;
        for (int y = int(r.y * 2); y < int(r.bottom() * 2); ++y)
            for (int x = int(r.x * 2); x < int(r.right() * 2); ++x) {
                const uint8_t * p = &data[size_t(y * w + x) * 4];
                out = std::max(out, alpha ? int(p[3]) : std::max({ int(p[0]), int(p[1]), int(p[2]) }));
            }
        return out;
    }
};
}  // namespace

TEST("the shaders draw each look, each rim, the buttons, and an error") {
    const auto renderer = hud::Renderer::make();
    CHECK(renderer.has_value());
    if (!renderer) return;
    const auto picture = [&](Pill & p, bool on_glass = false) {
        hud::Sketch s;
        p.it.draw(s, on_glass);
        return Pixels((*renderer)->picture(s, hud::kWindow, 2));
    };
    const Rect middle{ 280, 76, 28, 12 }, outside{ 0, 0, 588, 20 };
    for (int look = 0; look <= int(Scope::horizon_line); ++look) {
        Pill p;
        p.it.look = { .scope = Scope(look) };
        p.now     = { .mode = hud::Mode::listening, .level = 0.8f };
        p.run(0.5f);
        const Pixels with_plate = picture(p), on_glass = picture(p, true);
        CHECK(with_plate.strongest(middle) > 180);
        CHECK(with_plate.strongest(middle, true) == 255 || with_plate.strongest(middle, true) > 230);
        CHECK_EQ(with_plate.strongest(outside, true), 0);
        CHECK(on_glass.strongest(middle) > 180);
        CHECK(on_glass.strongest({ 290, 69.5f, 8, 0.5f }, true) < 60);  // The glass of macOS shows through.
    }
    for (int rim = 0; rim <= int(Rim::prism); ++rim) {
        Pill p;
        p.it.look = { .rim = Rim(rim), .words = true };
        p.now     = { .mode = hud::Mode::listening, .level = 0.8f, .text = "hello world", .recording = Kind::hands_free };
        p.run(1);
        const Rect   pill = p.it.pill();
        const Pixels image = picture(p, true);
        CHECK(image.strongest({ pill.center().x - 20, 74, 40, 16 }) > 200);           // The words.
        CHECK(image.strongest({ pill.right() - 4, 72, 4, 20 }) > 60);                 // The rim.
        CHECK(image.strongest(Rect{ pill.right() - 19, 82, 0, 0 }.inset(-6)) > 200);  // The button.
        CHECK(image.strongest(Rect{ pill.x + 19, 82, 0, 0 }.inset(-6)) > 150);
    }
    Pill p;
    p.now = { .mode = hud::Mode::error, .message = "Microphone access required" };
    p.run(0.5f);
    const Pixels image = picture(p);
    CHECK(image.strongest({ 200, 34, 188, 20 }) > 200);
    CHECK_EQ(image.strongest({ 294 - 110, 34, 4, 20 }, true) > 200, false);
}

namespace {
using Answer = std::optional<Result<>>;
Task<> load(Hud & hud, std::string path, Answer & out) { out = co_await hud.load_shaders(std::move(path)); }
}  // namespace

TEST("a developer loads other shaders while the app runs") {
    Rig        r;
    const auto file = [&](const char * name, std::string_view text) { return CHECK(write_file(r.dir / name, text).has_value()), r.dir / name; };
    const auto wait = [&](const std::string & path) {
        Answer out;
        start(load(r.hud, path, out));
        CHECK(run_until([&] { return out.has_value(); }, 20));
        return out.value_or(fail("no answer"));
    };
    // Each shape fills the picture with green.
    constexpr std::string_view kGreen = "#include <metal_stdlib>\nusing namespace metal;\n"
                                        "vertex float4 shape_corner(uint i [[vertex_id]]) { return float4(i & 1 ? 1 : -1, i >> 1 ? 1 : -1, 0, 1); }\n"
                                        "fragment float4 shape_color() { return float4(0, 1, 0, 1); }\n"
                                        "fragment float4 label_color() { return float4(0, 1, 0, 1); }\n";
    const std::string good = file("good.metal", kGreen);
    CHECK(wait(good).has_value());
    CHECK_EQ(r.host->shaders, good);
    if (!CHECK(r.host->renderer != nullptr)) return;
    hud::Sketch s;
    s.disc({ 5, 5 }, 2, hud::kPearl);
    const Pixels image(r.host->renderer->picture(s, { 10, 10 }, 2));
    CHECK(std::ranges::equal(std::span(image.data).first(4), std::array{ 0, 255, 0, 255 }));

    // After an error, the last good file stays.
    const auto refused = [&](const std::string & path, std::string_view why) {
        const auto answer = wait(path);
        CHECK(!answer && answer.error().message.contains(why));
        CHECK_EQ(r.host->shaders, good);
    };
    refused(file("bad.metal", std::format("{}float wrong() {{ return nothing; }}\n", kGreen)), "undeclared identifier 'nothing'");
    refused(file("empty.metal", ""), "shape_corner");  // Without a check of the functions, Metal stops the app.
    refused(file("half.metal", kGreen.substr(0, kGreen.rfind("fragment"))), "label_color");
    refused(r.dir / "missing.metal", "No such file");

    // Of two loads at the same time, only the last one counts. An empty path is the file of the app.
    Answer first, second;
    start(load(r.hud, good, first)), start(load(r.hud, "", second));
    CHECK(run_until([&] { return first && second; }, 20));
    CHECK(first && !*first && second && *second);
    CHECK_EQ(r.host->shaders, "");

    // The HUD ends during the load.
    auto   other = std::make_unique<Hud>(r.settings, [] { return true; }, std::make_unique<FakeHud>());
    Answer late;
    start(load(*other, good, late));
    other.reset();
    CHECK(run_until([&] { return late.has_value(); }, 20));
    CHECK(late && !*late);
}

}  // namespace cex
