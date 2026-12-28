#include "check.hpp"
#include "media/muffler.hpp"
#include "media/output.hpp"
#include "media/players.hpp"
#include "media/start_gate.hpp"
#include "media/synth.hpp"

#include "base/paths.hpp"
#include <algorithm>
#include <map>
#include <mutex>
#include <ranges>

namespace cex {
namespace {

// --- Sounds ---------------------------------------------------------------------------------------------------

TEST("synth: short, clean waves with silent ends") {
    for (const auto style : { Sound::taptic, Sound::felt, Sound::drop, Sound::whisper, Sound::subtle })
        for (const auto cue : { Cue::start, Cue::stop, Cue::cancel }) {
            const auto pcm = cue_clip(style, cue);
            CHECK(pcm.size() >= 480 && pcm.size() <= 3200);
            CHECK(pcm.front() == 0 && pcm.back() == 0);
            CHECK(std::ranges::all_of(pcm, [](float v) { return std::isfinite(v); }));
            const float peak = std::ranges::max(pcm | std::views::transform([](float v) { return std::abs(v); }));
            CHECK(peak > 0.01f && peak <= 0.95f);
            CHECK(std::abs(std::ranges::fold_left(pcm, 0.0, std::plus()) / double(pcm.size())) < 0.01);
        }
    CHECK(cue_clip(Sound::taptic, Cue::start) != cue_clip(Sound::taptic, Cue::stop));
    CHECK(cue_clip(Sound::taptic, Cue::error) == cue_clip(Sound::taptic, Cue::cancel));
    CHECK(cue_clip(Sound::off, Cue::start).empty());
}

TEST("sounds: each file has the format that the app reads") {
    const uint8_t header[] = { 'W', 'A', 'V', 'E', 'f', 'm', 't', ' ', 16, 0, 0, 0, 1, 0, 1, 0, 0x80, 0xbb, 0, 0, 0, 0x77, 1, 0, 2, 0, 16, 0, 'd', 'a', 't', 'a' };
    int           files    = 0;
    for (const auto & folder : list_folder(resource_path("sounds")))
        for (const auto & file : list_folder(resource_path("sounds/" + folder.name))) {
            const auto bytes = read_file(resource_path(std::format("sounds/{}/{}", folder.name, file.name)));
            CHECK(bytes && bytes->size() > 44 && std::ranges::equal(std::span(header), std::as_bytes(std::span(*bytes)).subspan(8, sizeof header), {}, {}, [](std::byte b) { return uint8_t(b); }));
            ++files;
        }
    CHECK_EQ(files, 27);
}

TEST("sounds: every style has a sound for each event, and `done` has none") {
    for (const auto & s : kSoundStyles) {
        for (const auto cue : { Cue::start, Cue::stop, Cue::cancel, Cue::error }) CHECK_EQ(cue_clip(s.style, cue).empty(), s.style == Sound::off);
        CHECK(cue_clip(s.style, Cue::done).empty());
    }
    CHECK_EQ(std::size(kSoundStyles), 13u);
    CHECK(cue_clip(Sound::classic, Cue::error) == cue_clip(Sound::classic, Cue::cancel));  // It has no file for an error.
}

struct FakeSpeaker final : Speaker {
    std::string & log;
    explicit FakeSpeaker(std::string & l) : log(l) {}
    void open() override { log += "open "; }
    void play(std::shared_ptr<const Clip> clip, float volume) override { log += std::format("{}@{} ", clip->size(), volume); }
    void close() override { log += "close "; }
};

TEST("sounds: the settings accept the names of Hex 3") {
    const std::pair<std::string_view, Sound> sounds[] = { { "warm_synth", Sound::analog }, { "soft-tone", Sound::soft }, { "classic_keys", Sound::classic }, { "signature", Sound::kalimba }, { "0", Sound::off } };
    for (const auto & [name, sound] : sounds) CHECK(parse_name<Sound>(name) == sound);
    CHECK(parse_name<OtherAudio>("underwater") == OtherAudio::muffle);
    CHECK(name_of(Sound::analog) == "analog" && name_of(OtherAudio::muffle) == "muffle");
}
TEST("sounds: the settings select the style and the volume") {
    TempFolder    dir;
    SettingsStore settings(dir / "settings.json");
    std::string   log;
    const auto    played = [&](auto f) {
        log.clear();
        {
            Sounds sounds(settings, std::make_unique<FakeSpeaker>(log));
            f(sounds);
        }  // The destructor waits for the sounds.
        return log;
    };
    const auto all = [](Sounds & s) { s.prepare(), s.play(Cue::start), s.play(Cue::done), s.play(Cue::error); };
    CHECK_EQ(played(all), "");  // Off is the default.
    CHECK(settings.update([](Settings & s) { s.sfx_preset = Sound::taptic, s.sfx_volume = 0.5; }).has_value());
    CHECK_EQ(played(all), "open 624@0.5 816@0.5 ");
    CHECK_EQ(played([](Sounds & s) { s.preview(Sound::felt), s.play(Cue::stop); }), "912@0.5 528@0.5 ");
    CHECK(settings.update([](Settings & s) { s.sfx_volume = 0; }).has_value());
    CHECK_EQ(played(all), "");
}

TEST("start gate: a shortcut of another app stays silent") {
    const auto t = Clock::now();
    StartGate  g(t, { .modifiers_only = true, .room = 0.03f });
    CHECK(!g.take_sound(t + 349ms) && !g.take_other_audio(t + 800ms));
    CHECK(!g.allows(Cue::stop) && !g.allows(Cue::cancel) && g.allows(Cue::error));
    CHECK(g.next() == t + 350ms);

    g.hear(0.12f, true, 640, t + 40ms);  // The key.
    CHECK(!g.take_other_audio(t + 40ms));
    g.hear(0.045f, true, 640, t + 100ms);  // Music from the speakers.
    CHECK(!g.take_other_audio(t + 100ms));
    g.hear(0.09f, true, 320, t + 120ms);  // A click.
    g.hear(0.01f, false, 320, t + 140ms);
    g.hear(0.09f, true, 320, t + 160ms);
    CHECK(!g.take_other_audio(t + 160ms) && !g.take_sound(t + 160ms));
    g.hear(0.09f, true, 320, t + 180ms);  // Speech.
    CHECK(g.take_other_audio(t + 180ms) && g.take_sound(t + 180ms));
    CHECK(!g.take_other_audio(t + 200ms) && !g.take_sound(t + 400ms));
    CHECK(g.allows(Cue::stop) && g.allows(Cue::cancel));
    CHECK(!g.next());
}

TEST("start gate: the times without speech") {
    const auto t = Clock::now();
    StartGate  hold(t, { .modifiers_only = true }), key(t, {}), tap(t, { .hands_free = true, .modifiers_only = true }), closed;
    CHECK(hold.take_sound(t + 350ms) && !hold.take_sound(t + 360ms));
    CHECK(!hold.take_other_audio(t + 1199ms) && hold.take_other_audio(t + 1200ms));
    CHECK(!key.take_sound(t + 39ms) && key.take_sound(t + 40ms));
    key.hear(0.09f, true, 640, t + 80ms);
    CHECK(tap.take_sound(t) && tap.take_other_audio(t));
    CHECK(!closed.take_sound(t + 1h) && !closed.take_other_audio(t + 1h));
}

// --- Other audio ----------------------------------------------------------------------------------------------

struct FakeOutput final : Output {
    struct Device {
        std::optional<float> volume;
        std::optional<bool>  muted;
        bool                 there = true, readable = true;
        float                steps = 0;  // Rounds the volume, as some devices do.
    };
    // The guard uses the object on another thread.
    struct State {
        std::mutex                    lock;
        std::map<std::string, Device> devices;
        std::string                   standard = "A";
        bool                          plays = true, can_muffle = true, muffled = false;
        int                           writes = 0, paused = 0, resumed = 0;
        Fn<void()>                    changed;
    };
    std::shared_ptr<State> s;
    explicit FakeOutput(std::shared_ptr<State> state) : s(std::move(state)) {}
    Device * find(const std::string & uid) {
        const auto it = s->devices.find(uid);
        return it != s->devices.end() && it->second.there ? &it->second : nullptr;
    }
#define LOCKED const std::scoped_lock guard(s->lock)
    std::string device() override { LOCKED; return s->standard; }
    std::shared_ptr<void> watch(Fn<void()> changed) override {
        s->changed = std::move(changed);
        return { &s, [this](void *) { s->changed = nullptr; } };
    }
    bool playing() override { LOCKED; return s->plays; }
    std::optional<float> volume(const std::string & uid) override { LOCKED; const auto * d = find(uid); return d && d->readable ? d->volume : std::nullopt; }
    bool set_volume(const std::string & uid, float v) override {
        LOCKED;
        auto * d = find(uid);
        if (!d || !d->volume) return false;
        ++s->writes;
        d->volume = d->steps ? std::round(v * d->steps) / d->steps : v;
        return true;
    }
    std::optional<bool> muted(const std::string & uid) override { LOCKED; const auto * d = find(uid); return d && d->readable ? d->muted : std::nullopt; }
    bool set_muted(const std::string & uid, bool on) override { LOCKED; auto * d = find(uid); return d && d->muted ? d->muted = on, true : false; }
    bool muffle() override { LOCKED; return s->muffled = s->can_muffle; }
    void unmuffle(const Fn<bool()> &) override { LOCKED; s->muffled = false; }
    void forget_muffle() override {}
    std::shared_ptr<void> pause_players() override { LOCKED; ++s->paused; return { &s, [this](void *) { LOCKED; ++s->resumed; } }; }
#undef LOCKED
};

struct GuardTest {
    TempFolder                         dir;
    std::shared_ptr<FakeOutput::State> s    = std::make_shared<FakeOutput::State>();
    std::string                        file = dir / "audio.json";
    std::optional<OtherAudioGuard>     guard;
    explicit GuardTest(FakeOutput::Device a) {
        s->devices["A"] = a;
        restart();
    }
    void restart() { guard.reset(), guard.emplace(std::make_unique<FakeOutput>(s), file); }
    // While the guard works, the test reads and changes the state only here.
    auto locked(auto f) const {
        const std::scoped_lock lock(s->lock);
        return f(*s);
    }
    float volume(const std::string & d = "A") const {
        return locked([&](auto & now) { return now.devices[d].volume.value_or(-1); });
    }
    bool muted() const {
        return locked([](auto & now) { return now.devices["A"].muted == true; });
    }
    bool volume_is(float v, const std::string & d = "A") const { return run_until([&] { return std::abs(volume(d) - v) < 0.0001f; }, 2); }
    // `during` runs in the middle of the dictation.
    void dictate(OtherAudio what, float expected, auto during) {
        guard->engage(what);
        CHECK(volume_is(expected));
        CHECK(run_until([] { return false; }, 0.03) == false);
        during();
        guard->release();
        restart();  // Waits for the work.
    }
};

TEST("guard: ducks and brings the volume back") {
    GuardTest t({ .volume = 0.8f });
    t.dictate(OtherAudio::duck, 0.16f, [&] { CHECK(file_exists(t.file)); });
    CHECK_EQ(t.volume(), 0.8f);
    CHECK(!file_exists(t.file));
    t.dictate(OtherAudio::duck, 0.16f, [&] { t.locked([](auto & now) { now.devices["A"].volume = 0.5f; }); });  // The user moves the volume.
    CHECK_EQ(t.volume(), 0.5f);
    t.dictate(OtherAudio::duck, 0.1f, [&] { t.locked([](auto & now) { now.devices["A"].readable = false; }); });  // A failed read is not a change of the user.
    CHECK_EQ(t.volume(), 0.5f);
    t.s->devices["A"].readable = true;

    const int writes = t.s->writes;
    t.s->plays       = false;
    t.dictate(OtherAudio::duck, 0.5f, [] {});  // Nothing plays.
    t.dictate(OtherAudio::nothing, 0.5f, [] {});
    t.s->plays = true;
    t.s->devices["A"].volume = 0.03f;
    t.dictate(OtherAudio::duck, 0.03f, [] {});  // Almost silent.
    CHECK_EQ(t.s->writes, writes);
}

TEST("guard: a short dictation ends the fade") {
    GuardTest t({ .volume = 0.6f });
    t.guard->engage(OtherAudio::duck);
    CHECK(run_until([&] { return t.volume() < 0.5f; }));
    CHECK(t.volume() > 0.13f);
    t.guard->release();
    CHECK(t.volume_is(0.6f));
    for (int i = 0; i < 4; ++i) t.guard->engage(OtherAudio::duck), t.guard->release();
    t.restart();
    CHECK_EQ(t.volume(), 0.6f);
}

TEST("guard: devices that round the volume") {
    GuardTest t({ .volume = 0.5f, .steps = 16 });
    t.dictate(OtherAudio::duck, 0.125f, [] {});
    CHECK_EQ(t.volume(), 0.5f);
}

TEST("guard: mutes with the switch, or with the volume") {
    GuardTest  t({ .volume = 0.6f, .muted = false });
    const auto mutes = [&] { return run_until([&] { return t.muted(); }, 1); };
    t.s->plays       = false;  // Something can start to play later.
    t.dictate(OtherAudio::mute, 0.6f, [&] { CHECK(mutes()); });
    CHECK(!t.muted());
    t.dictate(OtherAudio::mute, 0.6f, [&] { CHECK(mutes()), t.locked([](auto & now) { now.devices["A"].readable = false; }); });
    CHECK(!t.muted());
    t.s->devices["A"] = { .volume = 0.6f, .muted = true };
    t.dictate(OtherAudio::mute, 0.6f, [] {});
    CHECK(t.muted());  // The user muted it before.

    t.s->devices["A"] = { .volume = 0.6f };
    t.dictate(OtherAudio::mute, 0, [] {});
    CHECK_EQ(t.volume(), 0.6f);
    t.dictate(OtherAudio::mute, 0, [&] { t.locked([](auto & now) { now.devices["A"].volume = 0.4f; }); });
    CHECK_EQ(t.volume(), 0.4f);
}

TEST("guard: muffles or pauses only while something plays") {
    GuardTest t({ .volume = 0.5f });
    t.dictate(OtherAudio::muffle, 0.5f, [&] { CHECK(t.locked([](auto & now) { return now.muffled; })); });
    CHECK(!t.s->muffled);
    t.s->can_muffle = false;
    t.dictate(OtherAudio::muffle, 0.1f, [] {});  // Without the permission, the volume goes down.
    CHECK_EQ(t.volume(), 0.5f);
    t.dictate(OtherAudio::pause, 0.5f, [&] { CHECK(t.locked([](auto & now) { return now.paused == 1 && now.resumed == 0; })); });
    CHECK_EQ(t.s->resumed, 1);
    t.s->plays = false;
    t.dictate(OtherAudio::pause, 0.5f, [] {});
    CHECK_EQ(t.s->paused, 1);
}

TEST("guard: headphones that connect or leave during a dictation") {
    GuardTest t({ .volume = 0.8f });
    t.s->devices["B"] = { .volume = 0.5f };
    const auto move   = [&](const char * to) { t.locked([&](auto & now) { now.standard = to; }), t.s->changed(); };
    t.dictate(OtherAudio::duck, 0.16f, [&] {
        move("B");
        CHECK(t.volume_is(0.8f) && t.volume_is(0.1f, "B"));
    });
    CHECK(t.volume() == 0.8f && t.volume("B") == 0.5f);

    t.guard->engage(OtherAudio::duck);
    CHECK(t.volume_is(0.1f, "B"));
    t.locked([](auto & now) { now.devices["B"].there = false; });
    move("A");
    CHECK(t.volume_is(0.16f));
    t.guard->release();
    t.restart();
    CHECK(t.volume() == 0.8f && t.volume("B") == 0.1f);
    CHECK(file_exists(t.file));  // B gets its volume back when it returns.
    t.locked([](auto & now) { now.devices["B"].there = true; });
    t.dictate(OtherAudio::duck, 0.16f, [] {});
    CHECK(t.volume() == 0.8f && t.volume("B") == 0.5f);
    CHECK(!file_exists(t.file));
}

TEST("guard: the start after a crash repairs the audio") {
    GuardTest t({ .volume = 0.8f, .muted = false });
    const auto crash = [&](OtherAudio what, auto && done) {
        t.guard->engage(what);
        CHECK(run_until(done, 2));
        const auto state = read_file(t.file);
        t.guard.reset();  // The end of the app also repairs the audio, so the test makes the damage again.
        CHECK(state.has_value());
        CHECK(write_file(t.file, state.value_or("")).has_value());
    };
    crash(OtherAudio::duck, [&] { return t.volume() == 0.16f && read_file(t.file)->contains("0.16"); });
    t.s->devices["A"].volume = 0.16f;
    t.restart(), t.restart();
    CHECK_EQ(t.volume(), 0.8f);
    CHECK(!file_exists(t.file));

    crash(OtherAudio::mute, [&] { return t.muted(); });
    t.s->devices["A"].muted = true;
    t.restart(), t.restart();
    CHECK(!t.muted());

    CHECK(write_file(t.file, "not JSON").has_value());
    t.restart(), t.restart();
    CHECK_EQ(t.volume(), 0.8f);
}

TEST("muffler: clear, then under water, then clear again") {
    const double rate = 48'000;
    // The level of a tone at the end of `ms` milliseconds.
    const auto level = [&](Muffler & m, double hz, double ms, bool on) {
        double sum = 0, count = 0, phase = 0;
        for (int at = 0, n = int(rate * ms / 1000); at < n; at += 32) {
            Frame block[32];
            for (auto & x : block) x = Frame(float(0.5 * std::sin(phase += 2 * std::numbers::pi * hz / rate)));
            m.run(block, on);
            for (const auto & x : block)
                if (at > n - 4800) sum += double(x.x) * x.x, ++count;
        }
        return std::sqrt(sum / count) / (0.5 / std::numbers::sqrt2);
    };
    for (const auto & [hz, low, high] : { std::tuple(100.0, 0.36, 0.40), std::tuple(5000.0, 0.0, 0.0001) }) {
        Muffler m(rate);
        CHECK(std::abs(level(m, hz, 100, false) - 1) < 0.01);
        CHECK(m.clear());
        const double deep = level(m, hz, 600, true);
        CHECK(deep >= low && deep <= high);
        CHECK(!m.clear());
        (void) level(m, hz, 285, false);
        CHECK(m.clear());
        Frame same[] = { { 0.25f, -0.5f }, { 0.75f, 0.1f } };
        m.run(same, false);
        CHECK(same[0].x == 0.25f && same[0].y == -0.5f && same[1].x == 0.75f && same[1].y == 0.1f);
    }

    Muffler m(rate);
    Frame   silence[32]{}, bad[32];
    for (int i = 0; i < 20; ++i) m.run(silence, true);
    CHECK(m.clear());  // It waits for the first signal.
    std::ranges::fill(bad, Frame{ NAN, INFINITY });
    for (int i = 0; i < 100; ++i) m.run(bad, true);
    CHECK(std::ranges::all_of(bad, [](Frame x) { return x.x == 0 && x.y == 0; }));
    CHECK(std::isfinite(level(m, 100, 500, true)));
}

TEST("muffler: finds the tap behind the inputs of the output device") {
    using List = std::vector<UInt32>;
    CHECK(find_tap(List{}, List{ 2 }) == TapBuffers{ 0, 1 });
    CHECK(find_tap(List{}, List{ 1, 1 }) == TapBuffers{ 0, 2 });
    CHECK(find_tap(List{ 1 }, List{ 1, 2 }) == TapBuffers{ 1, 2 });  // A headset with a microphone.
    CHECK(find_tap(List{ 2, 1 }, List{ 2, 1, 1, 1 }) == TapBuffers{ 2, 4 });
    for (const auto & [output, ours] : { std::pair(List{}, List{}), std::pair(List{ 1 }, List{ 1 }), std::pair(List{ 1 }, List{ 2, 1 }), std::pair(List{ 1 }, List{ 2 }), std::pair(List{ 1 }, List{ 1, 1 }),
                                         std::pair(List{}, List{ 1 }), std::pair(List{}, List{ 2, 2 }) })
        CHECK(!find_tap(output, ours));
}

// One call of the audio thread with a clear filter. A buffer without samples is off.
using Buffer = std::pair<UInt32, std::vector<float>>;  // The number of channels, and the samples.
std::vector<Buffer> after_muffle(std::vector<Buffer> in, TapBuffers tap, std::vector<Buffer> out) {
    const auto list = [](std::vector<Buffer> & buffers) {
        std::vector<std::byte> bytes(offsetof(AudioBufferList, mBuffers) + buffers.size() * sizeof(AudioBuffer));
        auto &                 l = *reinterpret_cast<AudioBufferList *>(bytes.data());
        for (auto & [channels, samples] : buffers) l.mBuffers[l.mNumberBuffers++] = { channels, UInt32(samples.size() * sizeof(float)), samples.empty() ? nullptr : samples.data() };
        return bytes;
    };
    auto    from = list(in), to = list(out);
    Muffler muffler(48'000);
    muffle(*reinterpret_cast<AudioBufferList *>(from.data()), tap, *reinterpret_cast<AudioBufferList *>(to.data()), muffler, false);
    return out;
}
TEST("muffler: the tap goes to the speaker, but a microphone never does") {
    using List = std::vector<Buffer>;
    const Buffer both{ 2, { 1, 2, 3, 4, 5, 6 } }, left{ 1, { 1, 3, 5 } }, right{ 1, { 2, 4, 6 } }, microphone{ 1, { 9, 9, 9 } }, off{ 1, {} };
    const Buffer old{ 2, { 7, 7, 7, 7, 7, 7 } }, old_mono{ 1, { 7, 7, 7 } }, silence{ 2, { 0, 0, 0, 0, 0, 0 } };
    CHECK(after_muffle({ both }, { 0, 1 }, { old }) == List{ both });
    CHECK(after_muffle({ both }, { 0, 1 }, { old_mono, old_mono }) == List{ left, right });
    CHECK(after_muffle({ left, right }, { 0, 2 }, { old }) == List{ both });
    CHECK(after_muffle({ both }, { 0, 1 }, { old_mono }) == List{ { 1, { 1.5f, 3.5f, 5.5f } } });
    CHECK(after_muffle({ off, both }, { 1, 2 }, { old }) == List{ both });  // The microphone of a headset is off.
    CHECK(after_muffle({ { 2, { 1, 2 } } }, { 0, 1 }, { old }) == List{ { 2, { 1, 2, 0, 0, 0, 0 } } });

    CHECK(after_muffle({ microphone, both }, { 1, 2 }, { old }) == List{ silence });
    CHECK(after_muffle({ microphone, both }, { 0, 1 }, { old }) == List{ silence });
    CHECK(after_muffle({ microphone }, { 0, 1 }, { old }) == List{ silence });
    CHECK(after_muffle({ off, both, both }, { 1, 2 }, { old }) == List{ silence });
    CHECK(after_muffle({ off }, { 0, 1 }, { old }) == List{ silence });
    CHECK(after_muffle({}, { 0, 1 }, { old }) == List{ silence });
    CHECK(after_muffle({ both }, { 0, 1 }, {}).empty());
}

TEST("players: only the players that Cex paused play again") {
    TempFolder        dir;
    const std::string script = dir / "osascript", log = dir / "log";
    CHECK(write_file(script, std::format("#!/bin/sh\necho \"$2 [$3]\" >> {0}\ncase \"$2\" in set*) echo Music ;; esac\n", log), 0700).has_value());
    auto       paused = pause_players({ kMediaPlayers[0], kMediaPlayers[1] }, script);
    const auto text   = [&] { return read_file(log).value_or(""); };
    CHECK(run_until([&] { return text().contains("return paused []"); }));
    CHECK(text().contains("tell application \"Music\"\nif player state is playing then\npause\nset end of paused to \"Music\""));
    CHECK(text().contains("tell application \"Spotify\"") && !text().contains("VLC"));
    CHECK(!text().contains("on run argv"));
    paused.reset();
    CHECK(run_until([&] { return text().contains("end run [Music]"); }));
    CHECK(text().contains("if player state is paused then play"));

    CHECK(pause_players({}) == nullptr);
    remove_file(log);
    CHECK(write_file(script, std::format("#!/bin/sh\necho x >> {0}\n", log), 0700).has_value());  // Nothing played.
    paused = pause_players({ kMediaPlayers[2] }, script);
    CHECK(run_until([&] { return !text().empty(); }));
    paused.reset();
    run_until([] { return false; }, 0.2);
    CHECK_EQ(text(), "x\n");
}

}  // namespace
}  // namespace cex
