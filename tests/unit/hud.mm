#include "hud/hud.hpp"

#include "check.hpp"
#include "fake_hud.hpp"
#include "hud/curves.hpp"
#include "hud/glass_rim.hpp"
#include "hud/island_body.hpp"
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
    ui::Stage     stage{ [this](ui::Ui & ui) { host->buttons(ui); }, hud::kWindow, ui::make_theme(true) };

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

TEST("a spring with a bounce goes past its target and ends exactly there") {
    for (const float hz : { 30.f, 120.f }) {
        hud::Glide walls{ .value = 100 }, quiet{ .value = 100 };
        float      most = 0, most_quiet = 0;
        int        steps = 0;
        while (walls.step(200, hud::swing(0.34f, 0.2f), 1 / hz, 0.04f)) most = std::max(most, walls.value), ++steps;
        while (quiet.step(200, hud::swing(0.34f), 1 / hz, 0.04f)) most_quiet = std::max(most_quiet, quiet.value);
        CHECK(most > 200.5f && most < 203 && most_quiet < 200.1f);
        CHECK(walls.value == 200 && walls.velocity == 0 && float(steps) / hz < 0.8f);
    }
}

// --- The light of an island ----------------------------------------------------------------------------------------

namespace {
using enum hud::IslandLight::Color;
struct Edge {
    hud::IslandLight light;
    hud::IslandLight::Aim aim;
    float hz = 120;
    std::optional<std::chrono::milliseconds> wait;  // After the last step.

    hud::IslandGlow run(float seconds, const Fn<void(const hud::IslandGlow &)> & see = {}) {
        for (int i = 0; i < int(std::lround(seconds * hz)); ++i) {
            wait = light.step(aim, 1 / hz);
            if (see) see(light.glow());
        }
        return light.glow();
    }
};
}  // namespace

TEST("the light of a new recording runs once around the island and stays at its left end") {
    for (const float hz : { 60.f, 120.f }) {
        Edge e{ .aim = { .color = red }, .hz = hz };
        e.light.launch();
        const auto start = e.run(0.05f);
        CHECK(start.red == 1 && start.light.angle > 1.4f && start.light.dock < 0.05f && start.light.voice > 0.6f);
        float turned = start.light.angle, last = turned;
        e.run(1.5f, [&](const hud::IslandGlow & g) {
            const float by = hud::wrap(g.light.angle - last, hud::kTurn);
            CHECK(by < 1);  // It never goes back.
            turned += by, last = g.light.angle;
        });
        CHECK(std::abs(turned - 2 * hud::kTurn) < 0.01f);
        CHECK(e.light.glow().light.angle == 0 && e.light.glow().light.dock == 1);
        CHECK(!e.wait);  // Without a voice and without a breath, it needs no frames.
    }
}
TEST("the light of an island breathes, and it follows the voice") {
    using namespace std::chrono_literals;
    Edge  e{ .aim = { .color = red, .breath = 1 } };
    float low = 1, high = 0;
    e.run(3);
    e.run(2, [&](const hud::IslandGlow & g) { low = std::min(low, g.light.voice), high = std::max(high, g.light.voice); });
    CHECK(low > 0.07f && low < 0.12f && high > 0.18f && high < 0.23f);
    CHECK(e.wait == 33ms);  // A breath needs fewer frames than a voice.
    e.aim.level = 0.9f;
    CHECK(e.run(0.04f).light.onset > 0.9f && e.wait == 0ms);
    CHECK(e.run(0.5f).light.voice > 0.89f);
    e.aim.level = e.aim.breath = 0;
    CHECK(std::abs(e.run(4).light.voice - 0.15f) < 0.001f && !e.wait);
}
TEST("the light runs around the island while the app works") {
    Edge e{ .aim = { .color = red } };
    e.run(1), e.aim.runs = true, e.run(1);
    float turned = 0, last = e.light.glow().light.angle;
    e.run(1, [&](const hud::IslandGlow & g) { turned += hud::wrap(g.light.angle - std::exchange(last, g.light.angle), hud::kTurn); });
    CHECK(turned > 5 && turned < 9 && e.light.glow().light.dock < 0.01f && e.light.glow().light.voice >= 0.79f);
    e.aim.runs = false;
    e.run(2, [&](const hud::IslandGlow & g) { CHECK(hud::wrap(g.light.angle - std::exchange(last, g.light.angle), hud::kTurn) < 0.5f); });
    CHECK(e.light.glow().light.angle == 0 && e.light.glow().light.dock == 1 && !e.wait);
}
TEST("the colors of an island change slowly, and then nothing moves") {
    const auto frames = [](Edge & e) {
        int n = 0;
        do e.run(1 / e.hz), ++n;
        while (e.wait && n < 1000);
        return n;
    };
    Edge e{ .aim = { .color = red } };
    e.run(1), e.aim.color = amber;
    CHECK(frames(e) < 120);
    CHECK(e.light.glow() == (hud::IslandGlow{ .light = { .dock = 1 }, .amber = 1 }));
    e.aim.color = clear;
    CHECK(frames(e) < 120);
    CHECK(e.light.glow() == (hud::IslandGlow{ .light = { .dock = 1 } }) && !e.wait);

    e.light.sent();
    CHECK(e.run(0.05f).green == 0 && e.run(0.22f).green > 0.99f && e.wait);
    CHECK(e.run(0.9f).green < 0.2f && e.run(1.2f).green == 0 && !e.wait);

    // With reduced motion, the light changes only its color.
    Edge still{ .aim = { .color = red, .level = 1, .breath = 1, .runs = true, .still = true } };
    still.run(0.2f, [](const hud::IslandGlow & g) { CHECK(g.light.angle == 0 && g.light.dock == 1 && g.light.onset == 0); });
    CHECK(std::abs(still.run(2).light.voice - 0.22f) < 0.001f && still.light.glow().red == 1 && !still.wait);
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
    const auto at = [](HudAnchor a, const ui::Screen & s) { return hud::place(a, s, 28); };
    for (const HudAnchor a : { HudAnchor::automatic, HudAnchor::notch }) {
        const auto p = at(a, kLaptop);
        CHECK(!p.at_bottom);
        CHECK_EQ(p.window.y, 36.f);  // Under the camera, next to the menu bar.
        CHECK_EQ(p.window.x, 462.f);
        CHECK_EQ(p.pill(28).y, 38.f);
    }
    const auto automatic = at(HudAnchor::automatic, kLarge);
    CHECK(automatic.at_bottom);
    CHECK_EQ(automatic.window.y, 1440.f - 120);
    CHECK_EQ(automatic.window.x, 1512.f + (2560 - 588) / 2);
    CHECK_EQ(automatic.pill(28).y, 82.f);
    CHECK(at(HudAnchor::notch, kLarge).window == at(HudAnchor::top, kLarge).window);
    CHECK_EQ(at(HudAnchor::top, kLarge).window.y, 25.f + 12);
    CHECK_EQ(at(HudAnchor::bottom, kLaptop).window.y, 938.f - 120);
    const ui::Screen tiny{ .frame = { 0, 0, 400, 100 }, .visible = { 0, 0, 400, 100 } };
    CHECK(at(HudAnchor::bottom, tiny).window.x == 0 && at(HudAnchor::bottom, tiny).window.y == 0);
}
TEST("a pill at the bottom keeps its gap to the Dock") {
    // The top and the bottom of the pill on the screen.
    const auto pill = [](const ui::Screen & s, float height, float gap) {
        const auto  p      = hud::place(HudAnchor::bottom, s, height, gap);
        const float middle = p.window.y + p.pill(height).y;
        CHECK(p.window.y >= s.visible.y && p.window.bottom() <= std::max(s.visible.bottom(), s.visible.y + hud::kWindow.h));  // Nothing shows on the screen below.
        return std::pair(middle - height / 2, middle + height / 2);
    };
    for (const ui::Screen & s : { kLaptop, kLarge, kLeft })
        for (const float height : { 26.f, 28.f, 30.f }) {
            for (const float gap : { 0.f, 1.f, 12.f, 24.f, 25.f, 120.f, 400.f }) CHECK_EQ(pill(s, height, gap).second, s.visible.bottom() - gap);
            CHECK_EQ(pill(s, height, -15).second, s.visible.bottom());
        }
    CHECK_EQ(kLaptop.visible.bottom() - pill(kLaptop, 28, hud::kGap).second, 24.f);

    // The top of a small screen, or the camera, limits the gap.
    CHECK_EQ(pill({ .frame = { 0, 0, 1512, 338 }, .visible = { 0, 38, 1512, 300 } }, 28, 400).first, 38.f);
    CHECK_EQ(pill({ .frame = { 0, 0, 1512, 300 }, .visible = { 0, 0, 1512, 300 }, .notch = 192, .notch_height = 32 }, 28, 400).first, 32.f);

    // It has no effect at the top.
    for (const HudAnchor a : { HudAnchor::top, HudAnchor::notch }) CHECK(hud::place(a, kLaptop, 28, 400) == hud::place(a, kLaptop, 28, 0));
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
    CHECK(r.host->window == hud::place(HudAnchor::automatic, kLaptop, 28).window);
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
    CHECK(r.host->window == hud::place(HudAnchor::automatic, kLarge, 28).window);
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

    // A question during the recording is as important as an error.
    r.hud.show({ .phase = Phase::listening, .message = "Press again to discard this dictation" });
    CHECK(r.hud.visible() && r.host->said.size() == 2);
    r.hud.show({ .phase = Phase::listening });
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
    CHECK(r.host->window == hud::place(HudAnchor::bottom, kLaptop, 28).window);
    r.host->at = { 2000, 100 };
    r.run(0.1f);
    CHECK(r.host->window == hud::place(HudAnchor::bottom, kLaptop, 28).window);
    r.run(0.1f);
    CHECK(r.host->window == hud::place(HudAnchor::bottom, kLarge, 28).window);
    r.host->at = { 100, 100 };
    r.host->screens_changed();
    CHECK(r.host->window == hud::place(HudAnchor::bottom, kLaptop, 28).window);
}
TEST("the HUD moves at once when the user changes its gap to the Dock") {
    Rig r;
    CHECK(r.settings.update([](Settings & s) { s.anchor = HudAnchor::bottom, s.labs_hud_bottom_gap = 100; }).has_value());
    r.hud.show({ .phase = Phase::listening });
    r.run(1);
    const auto gap = [&] { return kLaptop.visible.bottom() - r.host->window.y - r.host->pill.bottom(); };
    CHECK_EQ(std::round(gap()), 24.f);  // The setting has no effect without its Lab.
    const auto change = [&](Fn<void(Settings &)> f) {
        const int placed = std::exchange(r.host->placed, 0);
        CHECK(placed <= 1 && r.settings.update(std::move(f)).has_value());
        return std::round(gap());
    };
    CHECK_EQ(change([](Settings & s) { s.labs_hud_height = true; }), 100.f);
    CHECK_EQ(change([](Settings & s) { s.labs_hud_bottom_gap = 400; }), 400.f);
    CHECK_EQ(change([](Settings & s) { s.labs_hud_bottom_gap = 10; }), 10.f);
    CHECK_EQ(change([](Settings & s) { s.labs_hud_bottom_gap = 0; }), 0.f);  // Only the pill moves, not its window.
    CHECK_EQ(change([](Settings & s) { s.sfx_volume = 0.3; }), 0.f);
    CHECK_EQ(r.host->placed, 0);
    CHECK_EQ(change([](Settings & s) { s.labs_hud_height = false; }), 24.f);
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
    std::vector<uint8_t> data;  // Red, green, blue, and alpha.
    int                  w = 0, h = 0;
    explicit Pixels(const ui::Image & i) : w(int(CGImageGetWidth(i.cg()))), h(int(CGImageGetHeight(i.cg()))) {
        const Cf<CFDataRef> bytes(CGDataProviderCopyData(CGImageGetDataProvider(i.cg())));
        for (int y = 0; y < h; ++y) data.append_range(std::span(CFDataGetBytePtr(bytes.get()) + size_t(y) * CGImageGetBytesPerRow(i.cg()), size_t(w) * 4));
        if ((CGImageGetBitmapInfo(i.cg()) & kCGBitmapByteOrderMask) == kCGBitmapByteOrder32Little)
            for (size_t k = 0; k < data.size(); k += 4) std::swap(data[k], data[k + 2]);
    }
    [[nodiscard]] int red(Point p) const { return at(p)[0]; }
    [[nodiscard]] int green(Point p) const { return at(p)[1]; }
    [[nodiscard]] const uint8_t * at(Point p) const { return &data[size_t(int(p.y * 2) * w + int(p.x * 2)) * 4]; }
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
    for (int rim = 0; rim <= int(Rim::grail); ++rim) {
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

    // A question during the recording: the pill stays as it is, with the wave or with the words.
    for (const bool words : { false, true }) {
        Pill asks;
        asks.it.look = { .words = words };
        asks.now     = { .mode = hud::Mode::listening, .level = 0.6f, .text = "hello world", .message = "Press again to discard this dictation" };
        asks.run(0.5f);
        const Rect message{ 200, words ? 30.f : 34.f, 188, 16 };
        CHECK(picture(asks).strongest(message) > 150 && picture(asks).strongest(middle) > 150);
        asks.now.message = "";
        asks.run(0.5f);
        CHECK_EQ(picture(asks).strongest(message, true), 0);
    }
}

TEST("the edge of an island is clear glass, and a color comes from its left end") {
    hud::GlassRim rim;
    const auto    picture = [&](ui::Size size, const hud::IslandGlow & glow) {
        return Pixels(ui::Image::draw(size, 2, [&](ui::Canvas & c) { rim.draw(c, { 0, 0, size.w, size.h }, 22, glow); }));
    };
    const auto is_plain = [](const Pixels & p) { return p.strongest({ 20, 0, 60, 0.5f }) > 30 && p.strongest({ 20, 1, 60, 42 }, true) == 0; };  // A thin line at the edge.
    const ui::Size        pill{ 266, 44 }, sheet{ 400, 340 };
    const hud::IslandGlow clear{ .light = { .dock = 1 } }, red{ .light = { .dock = 1, .voice = 0.8f }, .red = 1 };
    CHECK(is_plain(picture(pill, red)));  // Not ready.
    int calls = 0;
    rim.prepare([&] { ++calls; }), rim.prepare([&] { ++calls; });
    CHECK(run_until([&] { return rim.ready(); }, 20) && calls == 1);

    const auto quiet = picture(pill, clear), loud = picture(pill, red), tall = picture(sheet, red), sent = picture(pill, { .light = { .dock = 1 }, .green = 1 });
    CHECK(quiet.strongest({ 0, 0, 60, 6 }) > 100 && quiet.strongest({ 100, 15, 60, 14 }) < 12);  // The light is at the top left and not in the middle.
    CHECK_EQ(quiet.strongest({ 0, 0, 1, 1 }, true), 0);                                             // Outside of the round corner.
    CHECK(quiet.red({ 1, 22 }) - quiet.green({ 1, 22 }) < 4);
    CHECK(loud.red({ 1, 22 }) > 150 && loud.green({ 1, 22 }) < loud.red({ 1, 22 }) / 2 && loud.red({ 1, 22 }) > 2 * loud.red({ 265, 22 }));
    CHECK(sent.green({ 1, 22 }) > 150 && sent.red({ 1, 22 }) < sent.green({ 1, 22 }));
    CHECK(tall.red({ 1, 22 }) > 2 * tall.green({ 1, 22 }) && tall.red({ 1, 200 }) - tall.green({ 1, 200 }) < 4);  // The lower part of a sheet stays clear.

    rim.free();
    CHECK(!rim.ready() && is_plain(picture(pill, red)));
    rim.prepare([&] { ++calls; }), rim.free();  // The graphics card comes too late.
    run_until([] { return false; }, 0.5);
    CHECK(!rim.ready() && calls == 1);
}

// --- The body of an island -----------------------------------------------------------------------------------------

namespace {
// A body on a display with 120 frames each second.
struct Body : hud::IslandBody {
    static constexpr float kFrame = 1 / 120.f;
    ui::Size               to{ 228, 44 };
    float                  low_w = 1e6f, high_w = 0, low_h = 1e6f, high_h = 0;  // Since the last `run`.
    // Returns the time until the rest, or the full time.
    float run(float seconds) {
        low_w = low_h = 1e6f, high_w = high_h = 0;
        for (float t = kFrame; t <= seconds; t += kFrame) {
            const bool moves = step(to, kFrame);
            low_w = std::min(low_w, width.value), high_w = std::max(high_w, width.value), low_h = std::min(low_h, height.value), high_h = std::max(high_h, height.value);
            if (!moves) return t;
        }
        return seconds;
    }
};
}  // namespace

TEST("an island comes as a small pill, and its walls spring to the content") {
    Body b;
    b.enter(b.to);
    CHECK(b.width.value == 0.22f * 228 && b.height.value == 44 && b.alpha.value == 0);
    CHECK(b.size().h < 44 && b.radius() == b.size().h / 2);
    b.run(0.1f);
    CHECK(b.width.value > 80 && b.width.value < 228 && b.alpha.value > 0.7f);
    CHECK(b.fit(228) < 1 && b.fit(228) * (228 - 12) <= b.width.value - 4 + 0.01f);  // The content fits between the walls.
    CHECK(b.run(1) < 0.8f);
    CHECK(b.width.value == 228 && b.scale.value == 1 && b.rise.value == 0 && b.alpha.value == 1);
    CHECK(b.high_w > 228 && b.high_w < 234);  // A small bounce.
    CHECK_EQ(b.radius(), 22.f);

    b.to = { 560, 439 };  // A list opens.
    b.run(1);
    CHECK(b.width.value == 560 && b.height.value == 439 && b.high_h > 440 && b.high_h < 450);
    CHECK_EQ(b.radius(), 22.f);
    b.to = { 228, 44 };
    b.run(1);
    CHECK(b.height.value == 44 && b.low_h == 44 && b.low_w < 228);  // The walls bounce, but the height does not go below a pill.
}

TEST("the walls of an island do not bounce into the content if it folds") {
    Body b;
    b.low = 36, b.folds = true, b.to = { 300, 193 };
    b.enter(b.to);
    CHECK_EQ(b.height.value, 193.f);
    b.run(1);
    b.to = { 110, 36 };
    b.run(1);
    CHECK(b.width.value == 110 && b.low_w >= 109.9f && b.height.value == 36);
}

TEST("an island goes away as a drop, and it can come back on the way") {
    Body b;
    b.to = { 560, 439 };
    b.enter(b.to), b.run(1);
    b.leave();
    b.run(0.06f);
    CHECK(b.alpha.value == 1 && b.height.value < 260);  // It fades later, and its height goes first.
    b.run(0.1f);
    CHECK(b.alpha.value < 0.5f && b.alpha.value > 0.1f && b.height.value < 65 && b.width.value > 100);
    CHECK(b.radius() > 0.98f * b.size().h / 2 && b.fit(560) < 0.5f);  // Round, and the content is small.
    b.run(1);
    CHECK(b.gone() && b.width.value < 53 && b.height.value == 44 && b.scale.value == 0.90f);

    b.enter(b.to), b.run(1), b.leave(), b.run(0.2f);
    const float alpha = b.alpha.value, width = b.width.value;
    b.come_back();
    b.step(b.to, Body::kFrame);
    CHECK(std::abs(b.alpha.value - alpha) < 0.1f && std::abs(b.width.value - width) < 30);  // No jump.
    b.run(1);
    CHECK(!b.gone() && b.alpha.value == 1 && b.width.value == 560 && b.height.value == 439 && b.round.value == 0);
}

TEST("with reduced motion an island only fades") {
    Body b;
    b.still = true;
    b.enter(b.to);
    b.step(b.to, Body::kFrame);
    CHECK(b.size() == ui::Size{ 228, 44 } && b.rise.value == 0 && b.alpha.value < 0.2f);
    b.run(1);
    b.to = { 560, 439 };
    CHECK(b.run(1) == Body::kFrame && b.size() == b.to);  // One frame.
    b.leave(), b.run(0.1f);
    CHECK(b.size() == b.to && b.alpha.value < 0.5f && b.alpha.value > 0);
    b.run(1);
    CHECK(b.gone());
}

TEST("a frame that comes late does not jump") {
    hud::FrameTime t;
    CHECK_EQ(t.step(100, false), 1 / 120.f);
    CHECK(std::abs(t.step(100.016, true) - 0.016f) < 1e-4f);
    CHECK_EQ(t.step(102, true), 0.05f);
    CHECK_EQ(t.step(130, false), 1 / 120.f);  // After a rest.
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
