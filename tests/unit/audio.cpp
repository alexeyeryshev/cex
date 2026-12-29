#include "audio/blocks.hpp"
#include "audio/devices.hpp"
#include "audio/file.hpp"
#include "audio/hal.hpp"
#include "audio/pauses.hpp"
#include "audio/recordings.hpp"
#include "base/async.hpp"
#include "check.hpp"

#include <atomic>
#include <cmath>
#include <csignal>
#include <mutex>
#include <numbers>
#include <sys/resource.h>
#include <sys/stat.h>
#include <thread>

namespace cex {
static void spit(const std::string & path, std::string_view data) { CHECK(write_file(path, data)); }
static bool same(std::span<const float> a, std::span<const float> b, float by) {
    return std::ranges::equal(a, b, [&](float x, float y) { return std::abs(x - y) <= by; });
}

// The bytes of a number, of samples, and of a 16-bit WAV file. The samples of two channels alternate.
template <std::integral T> static std::string bytes_of(T v) { return std::string(reinterpret_cast<const char *>(&v), sizeof v); }
static std::string bytes_of(std::span<const float> samples) {
    std::string out;
    for (const float v : samples) out += bytes_of(static_cast<int16_t>(v * 32'767));
    return out;
}
static std::string wav(uint32_t rate, uint16_t channels, const std::string & data, const std::string & extra = "", std::optional<uint32_t> claimed = {}) {
    const auto        frame = static_cast<uint16_t>(channels * 2);
    const std::string body  = "WAVEfmt " + bytes_of(16u) + bytes_of(uint16_t{ 1 }) + bytes_of(channels) + bytes_of(rate) + bytes_of(rate * frame) + bytes_of(frame) + bytes_of(uint16_t{ 16 }) + extra + "data" +
                             bytes_of(claimed.value_or(static_cast<uint32_t>(data.size()))) + data;
    return "RIFF" + bytes_of(static_cast<uint32_t>(body.size())) + body;
}

TEST("audio files") {
    const TempFolder   dir;
    std::vector<float> samples(16'000);
    for (size_t i = 0; i < samples.size(); ++i) samples[i] = 0.4f * std::sin(static_cast<float>(i) * 0.1f);
    const std::string pcm = bytes_of(samples), p = dir / "a.wav";
    spit(p, wav(16000, 1, pcm));
    const auto a = read_audio(p);
    CHECK(a && same(*a, samples, 1e-4f));
    spit(p, wav(16000, 1, pcm, "LIST" + bytes_of(3u) + "abc" + std::string(1, '\0')));  // A chunk with an odd size.
    CHECK(read_audio(p) == a);
    spit(p, wav(16000, 1, pcm, "", 0xFFFFFFFF));  // A recorder that did not write the final size.
    CHECK(read_audio(p) == a);
    std::string cut = wav(16000, 1, pcm);  // A recorder that stopped before it wrote the size of the file.
    spit(p, cut.replace(4, 4, 4, '\0'));
    CHECK(read_audio(p) == a);
    auto pieces = AudioReader::open(p);
    CHECK(pieces && pieces->size() == a->size() && pieces->rate() == 16'000 && pieces->channels() == 1 && !pieces->at_end());
    CHECK(pieces && pieces->read(10'000)->size() == 10'000 && pieces->read(10'000)->size() == 6'000 && pieces->at_end());
    spit(p, wav(32000, 1, pcm));  // Another rate goes through AudioToolbox.
    const auto b = read_audio(p);
    CHECK(b && std::abs(static_cast<int>(b->size()) - 8000) < 40);
    for (const std::string & bad : { std::string(), std::string("RIFF"), std::string("RIFF\0\0\0\0WAVE", 12), std::string(5000, 'x') }) {
        spit(p, bad);
        CHECK(!read_audio(p) || read_audio(p)->empty());
    }
    const std::string good = wav(16000, 1, pcm.substr(0, 64));
    for (int i = 0; i < 3000; ++i) {
        std::string x = good.substr(0, 1 + rng()() % good.size());
        x[rng()() % x.size()] = static_cast<char>(rng()());
        if (x.size() < 12 || x.compare(0, 4, "RIFF") || x.compare(8, 4, "WAVE")) continue;
        spit(p, x);
        (void) read_audio(p);
    }
}

// Each word is a tone of 240 ms, and one second of quiet noise is after it.
static std::vector<float> say(int words) {
    std::vector<float> out;
    for (int w = 0; w < words; ++w) {
        for (size_t i = 0; i < ms_to_samples(240); ++i) out.push_back(0.3f * std::sin(static_cast<float>(i) * 0.2f));
        for (size_t i = 0; i < ms_to_samples(1000); ++i) out.push_back(uniform(-0.0004f, 0.0004f));
    }
    return out;
}
static int count_words(std::span<const float> pcm) {
    int  n     = 0;
    bool sound = false;
    for (; pcm.size() >= 320; pcm = pcm.subspan(320))
        if (const bool now = level_of(pcm.first(320)).rms > 0.02f; std::exchange(sound, now) != now) n += now;
    return n;
}

TEST("a long file in pieces") {
    const TempFolder dir;
    const auto       pcm = say(100);  // 124 seconds.
    CHECK(write_wav(dir / "long.wav", pcm));
    for (const int64_t window_ms : { 45'000, 28'000, 5'000 }) {
        auto file = AudioReader::open(dir / "long.wav");
        if (!CHECK(file)) return;
        CHECK(file->size() == pcm.size() && file->rate() == 16'000 && file->channels() == 1);
        std::vector<float> all;
        int                words = 0;
        do {
            const auto piece = file->next(ms_to_samples(window_ms));
            if (!CHECK(piece && !piece->empty() && piece->size() <= ms_to_samples(window_ms))) return;
            words += count_words(*piece);  // No word is in two pieces.
            all.append_range(*piece);
        } while (!file->at_end());
        CHECK(words == 100 && same(all, pcm, 1e-4f) && file->next(16'000)->empty() && file->read(1)->empty());
    }
    auto               file = AudioReader::open(dir / "long.wav");
    std::vector<float> all;
    do {
        const auto step = file->read(7'777);
        if (!CHECK(step && (step->size() == 7'777 || file->at_end()))) return;
        all.append_range(*step);
    } while (!file->at_end());
    CHECK(same(all, pcm, 1e-4f));
}
TEST("a voice on the right channel of each format") {  // macOS reads MP3 and Ogg too, but it cannot write them.
    const TempFolder   dir;
    std::vector<float> right(4 * 44'100);
    for (size_t i = 0; i < right.size() / 2; ++i) right[2 * i + 1] = 0.5f * std::sin(static_cast<float>(i) * 0.06f);
    spit(dir / "right.wav", wav(44'100, 2, bytes_of(right)));
    for (const auto & [name, format] : std::initializer_list<std::pair<std::string_view, std::string_view>>{
             { "16k.wav", "WAVE -d LEI16@16000" }, { "float.wav", "WAVE -d LEF32" }, { "a.aiff", "AIFF -d BEI16" }, { "a.aifc", "AIFC -d ima4" }, { "a.flac", "flac -d flac" }, { "a.caf", "caff -d alac" },
             { "a.m4a", "m4af -d aac" }, { "a.mp4", "mp4f -d aac" }, { "a.aac", "adts -d aac" } }) {
        const std::string path = dir / name;
        CHECK(std::system(std::format("/usr/bin/afconvert -f {} {} {}", format, dir / "right.wav", path).c_str()) == 0);
        const auto pcm  = read_audio(path);
        auto       file = AudioReader::open(path);
        const auto all  = file ? file->read(SIZE_MAX) : std::unexpected(file.error());
        if (!check::that(pcm && all, path)) continue;
        const auto far = [&](double samples) { return std::abs(static_cast<double>(pcm->size()) - samples); };
        check::that(std::abs(level_of(*pcm).rms - 0.25f / std::sqrt(2.f)) < 0.004f && far(32'000) < 1'100, name);
        // The AAC decoder of macOS rounds the last bit in another way if the stack has another address.
        check::that(same(*all, *pcm, 1e-6f) && file->at_end() && file->channels() == 2 && far(static_cast<double>(file->size())) < 2, name);
    }
    spit(dir / "both.wav", wav(16'000, 2, bytes_of(std::vector{ .5f, 0.f, 0.f, .25f, -.5f, .5f })));
    CHECK(same(read_audio(dir / "both.wav").value_or(std::vector<float>{}), std::vector{ .25f, .125f, 0.f }, 1e-4f));

    // The second half of this file is not there, but the header has the full length.
    const std::string flac = read_file(dir / "a.flac").value_or("");
    CHECK(write_file(dir / "cut.flac", std::string_view(flac).substr(0, flac.size() / 2)));
    auto   cut  = AudioReader::open(dir / "cut.flac");
    size_t read = 0;
    if (!CHECK(cut && cut->size() == 32'000)) return;
    do {
        const auto piece = cut->next(ms_to_samples(5'000));
        if (!CHECK(piece && !piece->empty())) return;
        read += piece->size();
    } while (!cut->at_end());
    CHECK(read > 8'000 && read < 24'000);
}
TEST("a damaged file is an error or an end, not a crash") {
    const TempFolder dir;
    const auto       drain = [&](const std::string & path) -> std::optional<size_t> {
        auto   file = AudioReader::open(path);
        size_t n    = 0;
        while (file) {
            const auto piece = file->next(ms_to_samples(30'000));
            if (!piece) break;
            n += piece->size();
            if (file->at_end()) return n;
        }
        return {};
    };
    CHECK(write_wav(dir / "good.wav", say(3)) && drain(dir / "good.wav") == say(3).size());
    const std::string good = read_file(dir / "good.wav").value_or("");
    CHECK(::mkfifo((dir / "pipe.wav").c_str(), 0600) == 0);  // Must not wait for a writer.
    CHECK(write_file(dir / "empty.wav", "") && write_file(dir / "text.mp3", "this is not a song"));
    for (const auto name : { "missing.wav", "", "pipe.wav", "empty.wav", "text.mp3" }) CHECK(!drain(dir / name) && !read_audio(dir / name));
    CHECK_EQ(read_audio("/none.wav").error().message, "could not decode audio file '/none.wav'");
    CHECK(write_file(dir / "header.wav", good.substr(0, 44)) && drain(dir / "header.wav").value_or(0) == 0);
    CHECK(write_file(dir / "cut.wav", good.substr(0, good.size() / 2)) && drain(dir / "cut.wav").value_or(0) <= say(3).size());
    for (int i = 0; i < 300; ++i) {
        std::string bytes = good.substr(0, 4'000);
        for (int n = 0; n < 4; ++n) bytes[rng()() % (i % 2 ? 44 : bytes.size())] = static_cast<char>(rng()());
        CHECK(write_file(dir / "fuzz.wav", bytes));
        (void) drain(dir / "fuzz.wav");
    }
}
TEST("the WAV writer") {
    const TempFolder dir;
    auto             w = WavWriter::create(dir / "w.wav");
    CHECK(w);
    std::vector<float> pcm(1600);
    for (size_t i = 0; i < pcm.size(); ++i) pcm[i] = 0.5f * std::sin(static_cast<float>(i) * 0.1f);
    for (int i = 0; i < 10; ++i) {
        CHECK(w->add(pcm));
        const auto back = read_audio(dir / "w.wav");  // The file is valid after each block.
        CHECK(back && back->size() == 1600u * static_cast<size_t>(i + 1) && std::abs(back->back() - pcm.back()) < 1e-4f);
    }
    CHECK(w->bytes() == 32'044 && !WavWriter::create(dir / "none/x.wav"));
}

static std::vector<float> tone(double hz, double rate, size_t n, double volume = 0.5) {
    std::vector<float> out(n);
    for (size_t i = 0; i < n; ++i) out[i] = static_cast<float>(volume * std::sin(2 * std::numbers::pi * hz * static_cast<double>(i) / rate));
    return out;
}

TEST("the converter to 16 kHz") {
    for (const double rate : { 8'000., 11'025., 16'000., 22'050., 24'000., 32'000., 44'100., 48'000., 88'200., 96'000., 192'000., 47'999. }) {
        const auto in  = tone(1000, rate, static_cast<size_t>(rate));
        const auto out = Resampler(rate).add(in);
        CHECK(std::abs(static_cast<double>(out.size()) - 16'000) < 40);
        // The tone keeps its phase and its volume.
        double worst = 0;
        for (size_t i = 100; i + 100 < out.size(); ++i) worst = std::max(worst, std::abs(out[i] - 0.5 * std::sin(2 * std::numbers::pi * i / 16)));
        CHECK(worst < (rate == 47'999. ? 0.1 : 2e-3));
        const auto high = Resampler(rate).add(tone(10'000, rate, static_cast<size_t>(rate)));
        if (rate >= 24'000) CHECK(level_of(std::span(high).subspan(100)).rms < 1e-3f);  // It would sound like 6 kHz.
        // The parts do not matter.
        Resampler          parts(rate);
        std::vector<float> joined;
        for (size_t at = 0; at < in.size();) {
            const size_t n = std::min<size_t>(in.size() - at, rng()() % 700);
            joined.append_range(parts.add(std::span(in).subspan(at, n)));
            at += n;
        }
        CHECK(joined == out);
    }
}

// Sounds for the rules. A voice has syllables: 240 ms of sound and 60 ms of the room.
std::vector<float> noise(int ms, float volume) {
    std::vector<float> out(ms_to_samples(ms));
    for (float & v : out) v = uniform(-volume, volume);
    return out;
}
std::vector<float> voice(int ms, double volume = 0.1) { return tone(200, 16'000, ms_to_samples(ms), volume); }
std::vector<float> syllables(int ms, float room = 0.0005f) {
    std::vector<float> out;
    for (; ms > 0; ms -= 300) out.append_range(noise(60, room)), out.append_range(voice(240));
    return out;
}
std::vector<float> join(std::initializer_list<std::vector<float>> parts, float gain = 1) {
    std::vector<float> out;
    for (const auto & p : parts) out.append_range(p);
    for (float & v : out) v *= gain;
    return out;
}
// The same voice through a loud microphone and through very quiet ones.
constexpr float kMicrophones[] = { 1, 0.1f, 0.01f, 0.005f };

TEST("levels") {
    CHECK(std::abs(level_of(std::vector<float>(100, 0.5f)).rms) < 1e-6f);  // A constant is not sound.
    const auto level = level_of(tone(100, 16'000, 1600));
    CHECK(std::abs(level.peak - 0.5f) < 1e-3f && std::abs(level.rms - 0.35355f) < 1e-3f);
    // The rumble of a room counts less than a voice.
    const auto loud = [](double hz) { return loudness_of(tone(hz, 16'000, 1600)); };
    CHECK(std::abs(loud(1'000) + 9) < 0.5f && loud(200) > -11.5f && loud(50) < -18 && loud(20) < -25);
    CHECK(loudness_of({}) == kNoSound && loudness_of(std::vector<float>(100)) == kNoSound && loudness_of(std::vector<float>(100, 0.5f)) == kNoSound);

    Loudness l(100 * 320);
    CHECK(l.empty() && l.room() == kNoSound && l.voice() == kNoSound);
    l.add(kNoSound, 320);
    CHECK(l.empty());  // The device starts.
    for (int i = 0; i < 90; ++i) l.add(i % 2 ? -70 : -50, 320);
    l.add(-5, 320), l.add(-100, 320);  // A click and a gap.
    CHECK(l.room() == -70 && l.voice() == -50);
    for (int i = 0; i < 20; ++i) l.add(kNoSound, 320);
    CHECK(l.room() == kNoSound && l.voice() == -50);
    for (int i = 0; i < 200; ++i) l.add(-30.4f, 160);
    CHECK(l.room() == -41 && l.voice() == -30);  // Only the last seconds count. So loud a sound is not a room.
    l.clear();
    CHECK(l.empty());
}
TEST("the voice gate") {
    for (const float gain : kMicrophones) {
        VoiceGate  gate;
        const auto flags = [&](const std::vector<float> & sound) {  // Of each 20 ms: speech, quiet, or something between.
            std::string out;
            for (size_t at = 0; at + 320 <= sound.size(); at += 320) {
                auto pcm = std::vector(sound.begin() + static_cast<ptrdiff_t>(at), sound.begin() + static_cast<ptrdiff_t>(at) + 320);
                for (float & v : pcm) v *= gain;
                const auto f = gate.add(pcm);
                out += f.speech ? 's' : f.quiet ? 'q' : '-';
            }
            return out;
        };
        CHECK_EQ(flags(std::vector<float>(1600)), "-----");  // The device starts.
        CHECK_EQ(flags(noise(400, 0.002f)), std::string(20, 'q'));
        CHECK_EQ(flags(voice(200)), "ssssssssss");
        CHECK_EQ(flags(noise(100, 0.002f)), "qqqqq");
        CHECK_EQ(flags(voice(60, 0.03)), "sss");      // A soft syllable.
        CHECK_EQ(flags(voice(60, 0.01)), "---");      // The end of a word. Or somebody else speaks.
        CHECK_EQ(flags(voice(60, 0.002)), "qqq");
        CHECK_EQ(flags(std::vector<float>(960)), "qqq");  // A headset can remove the noise.
        gate.begin();                                 // A new recording can be quieter.
        CHECK_EQ(flags(noise(400, 0.002f)), std::string(20, 'q'));
        CHECK_EQ(flags(voice(60, 0.01)), "sss");
    }
    // The noise of a fan is not a voice, and somebody who speaks from the start is not a fan.
    VoiceGate  gate;
    const auto speech = [&](const std::vector<float> & pcm) { return gate.add(pcm).speech; };
    for (int i = 0; i < 100; ++i) (void) speech(noise(20, 0.01f));
    CHECK(!speech(noise(20, 0.015f)) && speech(voice(20)));
    gate.begin();
    CHECK(speech(voice(20)) && speech(voice(20)));
}
TEST("a soft word is a pause, but it is not silence") {
    for (const float gain : kMicrophones) {
        VoiceGate  gate;
        const auto flags = [&](const std::vector<float> & sound) {  // Of each 20 ms: silent, a pause with a soft sound, or loud.
            std::string out;
            for (size_t at = 0; at + 320 <= sound.size(); at += 320) {
                auto pcm = std::vector(sound.begin() + static_cast<ptrdiff_t>(at), sound.begin() + static_cast<ptrdiff_t>(at) + 320);
                for (float & v : pcm) v *= gain;
                const auto f = gate.add(pcm);
                out += f.silent ? '_' : f.quiet ? 'q' : '-';
            }
            return out;
        };
        CHECK(flags(noise(400, 0.002f)).ends_with("__________"));
        CHECK_EQ(flags(voice(200)), "__--------");
        CHECK_EQ(flags(noise(200, 0.002f)), "qq________");  // It needs 60 ms.
        CHECK_EQ(flags(voice(200, 0.005)), "__qqqqqqqq");
        CHECK_EQ(flags(noise(200, 0.002f)), "qq________");
        CHECK_EQ(flags(voice(40)), "__");  // A click.
        CHECK_EQ(flags(noise(100, 0.002f)), "_____");
    }
}
TEST("the blocks of a listener") {
    VoiceGate          gate;
    BlockMaker         maker(48'000, gate);
    std::vector<float> all;
    std::vector<size_t> sizes;
    const auto         in = tone(300, 48'000, 48'000);
    for (size_t at = 0; at < in.size(); at += 1024)
        maker.add(std::span(in).subspan(at, std::min<size_t>(1024, in.size() - at)), [&](const AudioBlock & b) { all.append_range(b.original), sizes.push_back(b.pcm.size()); });
    CHECK(all == in && std::ranges::max(sizes) < 640);
    // Shorter blocks would have levels that jump with each period of a deep voice.
    CHECK(std::ranges::count_if(sizes, [](size_t n) { return n < 320; }) <= 2);
}
TEST("the tape between the threads") {
    constexpr uint64_t kAll = 400'000;
    int                ready = 0;
    Tape               tape(48'000, [&] { ++ready; });
    tape.wake(true);
    std::atomic<uint64_t> at = 0;  // The position of the reader.
    std::jthread          writer([&] {
        std::vector<float> part(256);
        for (uint64_t to = 0; to < kAll; to += part.size()) {
            for (size_t i = 0; i < part.size(); ++i) part[i] = static_cast<float>(to + i);
            while (to > at + 60'000) std::this_thread::yield();  // A device is slow, so it does not overtake the reader.
            tape.write(part);
        }
    });
    bool good = true;
    while (at < kAll) {
        const uint64_t end = tape.end();
        const auto     got = tape.read(at, end);
        good               = good && got.size() == end - at;
        for (size_t i = 0; i < got.size(); ++i) good = good && got[i] == static_cast<float>(at + i);
        at = end;
    }
    CHECK(good && tape.read(at, at).empty());
    CHECK(tape.read(0, at).size() >= 96'000 && tape.read(0, at).size() < 131'072);  // The last two seconds.
    CHECK(run_until([&] { return ready > 0; }));
    writer.join();
    run_until([] { return false; }, 0.02);
    const int before = ready;
    tape.wake(false);
    tape.write(std::vector<float>(9'600));
    CHECK(!run_until([&] { return ready > before; }, 0.05));
}
TEST("the channels of a device") {
    using hal::write_mono;
    Tape  tape(48'000, [] {});
    float left[600], right[600], both[1200];
    for (int i = 0; i < 600; ++i) left[i] = both[2 * i] = 0.5f, right[i] = both[2 * i + 1] = i == 7 ? NAN : 0.25f;
    AudioBufferList one{ 1, { { 2, sizeof both, both } } };
    write_mono(one, tape);
    CHECK_EQ(tape.end(), 600u);
    struct {
        AudioBufferList first;
        AudioBuffer     second;
    } two{ { 2, { { 1, sizeof left, left } } }, { 1, sizeof right - 40, right } };
    write_mono(two.first, tape);  // The buffers have different sizes.
    CHECK_EQ(tape.end(), 1190u);
    const auto got = tape.read(0, tape.end());
    CHECK(got[0] == 0.375f && got[7] == 0 && got[599] == 0.375f && got[607] == 0 && got[1189] == 0.375f);
    two.first.mBuffers[0].mData = nullptr;
    write_mono(two.first, tape);
    CHECK(tape.end() == 1780 && tape.read(1779, 1780).front() == 0.25f);
    AudioBufferList none{ 1, { { 0, 0, nullptr } } };
    write_mono(none, tape);
    CHECK_EQ(tape.end(), 1780u);
}

TEST("speech and pauses") {
    CHECK(!has_speech({}) && !has_speech(std::vector<float>(16'000, 0.5f)) && !has_speech(voice(40)));
    for (const float gain : kMicrophones) {
        const auto is_speech = [&](std::initializer_list<std::vector<float>> parts) { return has_speech(join(parts, gain)); };
        const auto room      = [](int ms) { return noise(ms, 0.001f); };
        CHECK(!is_speech({ room(2'000) }) && !is_speech({ room(500), voice(40), room(500), voice(40), room(500) }));  // Key clicks.
        CHECK(is_speech({ room(400), voice(300), room(400) }) && is_speech({ room(400), voice(300, 0.03), room(400) }));
        const auto range = speech_range(join({ room(400), voice(300), room(400) }, gain));
        CHECK(range && range->begin == 6'400 && range->end == 11'200);

        // After a pause, a soft sound can be the next word. The room is known from the time before.
        const float level  = loudness_of(join({ room(1'000) }, gain));
        const auto  silent = [&](std::initializer_list<std::vector<float>> parts) { return is_silent(join(parts, gain), level); };
        CHECK(is_silent({}, level) && silent({ room(3'000) }) && silent({ room(300), voice(10), room(300) }));
        CHECK(!silent({ room(300), voice(40, 0.004), room(300) }) && !silent({ voice(40), room(20) }) && !silent({ room(100), voice(30) }));
        // The last words are often very soft: here 6 dB above the room.
        const auto soft = [&](int ms) { return noise(ms, 0.002f); };
        CHECK(!silent({ room(300), soft(200), room(300) }) && !silent({ room(60), soft(100) }) && !silent({ soft(160) }) && !silent({ room(2'000), soft(240), room(20) }));
        CHECK(silent({ soft(80) }));  // No word is so short.
        // Somebody who spoke without a pause hides the room.
        CHECK(!is_silent(join({ voice(40, 0.01), room(60) }, gain), loudness_of(voice(100, 0.01 * gain))));
    }

    // The cuts are in the quiet places, and no part is short.
    const auto long_audio = join({ voice(38'000), noise(400, 0.001f), voice(30'000), noise(400, 0.001f), voice(20'000) });
    const auto parts      = split_audio(long_audio, 40 * 16'000);
    CHECK(parts.size() == 3 && parts[0].size() + parts[1].size() + parts[2].size() == long_audio.size() && parts[0].size() > 38'000 * 16 && parts[0].size() < 38'400 * 16);
    CHECK(parts[1].size() > 22'000 * 16 && parts[2].size() > 22'000 * 16);
    CHECK(split_audio(voice(1000), 0).size() == 1 && split_audio({}, 0).empty() && split_audio(voice(100'000), 40 * 16'000).size() == 3);
    for (const auto part : split_audio(voice(40'100), 40 * 16'000)) CHECK(part.size() > 17'000 * 16);

    // Each length in seconds: a part, a pause, a part, and so on. Returns the cuts in seconds, or nothing if they depend on the microphone.
    const auto cuts = [](const PauseCutter::Rules & rules, std::initializer_list<double> lengths) {
        std::vector<float> audio;
        bool               speaks = true;
        for (const double length : lengths) audio.append_range(std::exchange(speaks, !speaks) ? syllables(static_cast<int>(length * 1000)) : noise(static_cast<int>(length * 1000), 0.0005f));
        std::vector<std::vector<double>> all;
        for (const float gain : kMicrophones) {
            PauseCutter cutter(rules);
            const auto  pcm = join({ audio }, gain);
            auto &      out = all.emplace_back();
            for (size_t at = 0; at < pcm.size(); at += 777)
                for (const size_t cut : cutter.add(std::span(pcm).subspan(at, std::min<size_t>(777, pcm.size() - at)))) out.push_back(static_cast<double>(cut) / 16'000);
        }
        for (const auto & c : all) CHECK(c == all[0]);
        return all[0];
    };
    constexpr double kPause = 0.7, kShort = 0.5, kBreath = 0.24;
    const auto &     dictation = PauseCutter::kDictation, &meeting = PauseCutter::kMeeting;
    CHECK(cuts(dictation, { 5, kPause, 5 }).empty());  // Too short for a cut.
    const auto two = cuts(dictation, { 12, kPause, 12, kPause, 1 });
    CHECK(two.size() == 2 && two[0] > 12.02 && two[0] < 12.7 && two[1] > 24.72 && two[1] < 25.4);
    CHECK(cuts(dictation, { 12, kShort, 3 }).empty());
    CHECK(cuts(dictation, { 19, kShort, 3 }).size() == 1);  // The longer the part, the shorter the pause.
    CHECK(cuts(dictation, { 19, kBreath, 3 }).empty());
    CHECK(cuts(dictation, { 24, kBreath, 3 }).size() == 1);
    CHECK(cuts(dictation, { 0, 60 }).empty());
    const auto only = [&](double least, double most, std::vector<double> all) { return all.size() == 1 && all[0] > least && all[0] < most; };
    CHECK(only(3.02, 3.6, cuts(meeting, { 3, kPause })));
    CHECK(cuts(meeting, { 7.2, kShort, 0.3 }).empty());  // A meeting has a step at 8 seconds.
    CHECK(only(7.82, 8.3, cuts(meeting, { 7.8, kShort })));

    // The last word of a sentence can be too soft for the rules. A cut must not go through it.
    for (const int before : { 120, 200, 280, 360 })
        for (const float gain : kMicrophones) {
            PauseCutter cutter(dictation);
            const auto  room = [](int ms) { return noise(ms, 0.0005f); };
            const auto  made = cutter.add(join({ syllables(12'600), room(before), voice(200, 0.0018), room(700), syllables(600) }, gain));
            const auto  word = ms_to_samples(12'600 + before);
            CHECK(made.size() == 1 && (made[0] + 320 < word || made[0] > word + ms_to_samples(220)));
        }
}

static InputDevice device(std::string uid, bool bluetooth = false, bool built_in = false) { return { .uid = uid, .name = uid, .bluetooth = bluetooth, .built_in = built_in }; }

TEST("the choice of the microphone") {
    const Inputs all{ { device("bt", true), device("bi", false, true), device("usb") }, "bt" };
    const Inputs headset{ { device("bt", true), device("bi", false, true) }, "bt" }, only{ { device("bt", true) }, "bt" };
    const auto   pick = [](const Inputs & in, Microphone::Options o, std::string_view failed = {}) {
        const auto * d = choose_input(in, o, failed);
        return d ? d->uid : "-";
    };
    CHECK_EQ(pick(all, {}), "usb");                                        // Not the headset: its sound becomes bad.
    CHECK_EQ(pick(headset, {}), "bi");
    CHECK_EQ(pick(only, {}), "bt");                                        // Nothing else is there.
    CHECK_EQ(pick(all, { .avoid_bluetooth = false }), "bt");
    CHECK_EQ(pick(all, { .device = "bt" }), "bt");                         // The user chose it.
    CHECK_EQ(pick(all, { .device = "gone" }), "usb");
    CHECK_EQ(pick(only, { .device = "gone" }), "-");
    CHECK_EQ(pick(all, { .device = "usb" }, "usb"), "bi");
    CHECK_EQ(pick(all, { .device = "usb", .avoid_bluetooth = false }, "usb"), "bt");
    CHECK_EQ(pick(all, {}, "usb"), "bi");
    CHECK_EQ(pick({ { device("bi", false, true), device("usb") }, "bi" }, {}), "bi");
    for (const auto virtual_one : { "BlackHole 2ch", "hex microphone" }) CHECK_EQ(pick({ { device(virtual_one), device("bt", true) }, "bt" }, {}), "bt");
    CHECK_EQ(pick({}, {}), "-");

    // A closed lid switches the built-in microphone off.
    const auto lid = [](Inputs in) { return in.lid_closed = true, in; };
    CHECK_EQ(pick(lid({ { device("bi", false, true), device("usb") }, "bi" }), {}), "usb");
    CHECK_EQ(pick(lid(all), { .device = "bi" }), "usb");
    CHECK_EQ(pick(lid(headset), { .device = "bi" }), "bt");
    CHECK_EQ(pick(lid({ { device("bi", false, true) }, "bi" }), {}), "-");
}

// Devices that the test controls. The microphone calls them on its own thread.
struct FakeInputs final : InputHardware {
    struct State {
        std::mutex               lock;
        Inputs                   inputs{ { device("bi", false, true) }, "bi" };
        std::vector<std::string> opened, broken;
        std::shared_ptr<Tape>    tape;
        std::shared_ptr<Fn<void()>> lost, changed;
        int                      running = 0;
    };
    std::shared_ptr<State> s = std::make_shared<State>();

    Inputs inputs() override { const std::lock_guard g(s->lock); return s->inputs; }
    Result<Open> open(const std::string & uid, Fn<void()> ready, Fn<void()> lost) override {
        const std::lock_guard g(s->lock);
        s->opened.push_back(uid);
        if (std::ranges::contains(s->broken, uid)) return fail("{} is broken", uid);
        s->tape = std::make_shared<Tape>(48'000, std::move(ready));
        s->lost = std::make_shared<Fn<void()>>(std::move(lost));
        ++s->running;
        return Open{ s->tape, std::shared_ptr<void>(nullptr, [s = s](void *) { const std::lock_guard g(s->lock); --s->running; }) };
    }
    std::shared_ptr<void> watch(Fn<void()> changed) override {
        const std::lock_guard g(s->lock);
        return s->changed = std::make_shared<Fn<void()>>(std::move(changed));
    }
};
struct MicrophoneTest {
    std::shared_ptr<FakeInputs::State> s;
    std::unique_ptr<Microphone>        microphone;
    std::vector<float>                 heard;
    int                                blocks = 0, original = 0;
    std::string                        error;
    Subscription                       failed;

    MicrophoneTest() {
        auto fake  = std::make_unique<FakeInputs>();
        s          = fake->s;
        microphone = std::make_unique<Microphone>(std::move(fake));
        failed     = microphone->failed.connect([this](const std::string & e) { error = e; });
    }
    auto listen(std::chrono::milliseconds before = 0ms) {
        return *microphone->listen(before, [this](const AudioBlock & b) {
            heard.append_range(b.pcm);
            original += static_cast<int>(b.original.size());
            ++blocks;
        });
    }
    std::vector<std::string> opened() { const std::lock_guard g(s->lock); return s->opened; }
    int                      running() { const std::lock_guard g(s->lock); return s->running; }
    // The device before it is closed, so the main thread knows the new one.
    bool                     opens(size_t n) { return run_until([&] { return opened().size() == n && running() == 1 && microphone->open(); }); }
    void                     play(int ms, double hz = 500) {
        std::shared_ptr<Tape> tape;
        { const std::lock_guard g(s->lock); tape = s->tape; }
        std::jthread([&] { for (int i = 0; i < ms / 5; ++i) tape->write(tone(hz, 48'000, 240, 0.1)); });
    }
    void call(std::shared_ptr<Fn<void()>> FakeInputs::State::*what) {
        std::shared_ptr<Fn<void()>> f;
        { const std::lock_guard g(s->lock); f = (*s).*what; }
        (*f)();
    }
    void change(Inputs inputs) {
        { const std::lock_guard g(s->lock); s->inputs = std::move(inputs); }
        call(&FakeInputs::State::changed);
    }
};

TEST("a recording opens the microphone and closes it") {
    MicrophoneTest t;
    auto           l = t.listen(200ms);
    CHECK(t.opens(1) && t.heard.empty());
    t.play(100);
    CHECK(run_until([&] { return t.blocks > 0; }));
    l->flush();
    CHECK(t.heard.size() > 1500 && t.heard.size() <= 1600 && t.original == 4800);
    l.reset();
    CHECK(!t.microphone->open() && run_until([&] { return t.running() == 0; }));
    l = t.listen();  // It works again.
    CHECK(t.opens(2) && t.error.empty());
}
TEST("a recording starts with the sound before it") {
    MicrophoneTest t;
    t.microphone->configure({ .keep_open = true });
    CHECK(t.opens(1));
    t.play(1000);
    CHECK(!run_until([&] { return t.blocks > 0; }, 0.05));  // Nobody listens.
    auto l = t.listen(240ms);
    CHECK(t.heard.size() > 3700 && t.heard.size() <= 3840);
    // A second listener gets its own past, and both get the same blocks from now on.
    size_t other  = 0;
    auto   second = *t.microphone->listen(100ms, [&](const AudioBlock & b) { other += b.pcm.size(); });
    CHECK(other > 1500 && other <= 1600);
    t.play(100);
    l->flush();
    CHECK(t.heard.size() > 5300 && t.heard.size() <= 5440 && other > 3100);
    l.reset();
    t.play(20);
    second->flush();
    CHECK(other > 3400);
    second.reset();
    CHECK(t.microphone->open() && t.running() == 1);
    t.microphone->configure({});
    CHECK(!t.microphone->open());
}
TEST("the microphone follows the devices") {
    MicrophoneTest t;
    int            changes = 0;
    const auto     c       = t.microphone->devices_changed.connect([&] { ++changes; });
    t.microphone->configure({ .keep_open = true });
    CHECK(t.opens(1) && t.opened().back() == "bi" && changes == 1);
    const Inputs both{ { device("bi", false, true), device("usb") }, "bi" };
    t.change(both);
    CHECK(run_until([&] { return changes == 2; }) && t.opened().size() == 1);  // The default stays.
    t.microphone->configure({ .device = "usb", .keep_open = true });
    CHECK(t.opens(2) && t.opened().back() == "usb");
    {
        const auto l = t.listen();
        t.microphone->configure({ .keep_open = true });  // Waits for the end of the recording.
        CHECK(!run_until([&] { return t.opened().size() > 2; }, 0.05));
    }
    CHECK(t.opens(3) && t.opened().back() == "bi");
    {
        const auto l = t.listen();
        t.change({ both.devices, "usb" });  // A new default is urgent.
        CHECK(t.opens(4) && t.opened().back() == "usb");
        t.play(100);
        CHECK(run_until([&] { return t.blocks > 0; }));
        t.change({ { both.devices[0] }, "bi" });  // The device is gone.
        t.call(&FakeInputs::State::lost);
        CHECK(t.opens(5) && t.opened().back() == "bi" && t.error.empty());
    }
    CHECK(run_until([&] { return t.running() == 1; }));
}
TEST("a device that stops without a message") {
    MicrophoneTest t;
    const auto     l = t.listen();
    CHECK(t.opens(1));
    t.play(20);
    const auto start = Clock::now();
    CHECK(run_until([&] { return t.opened().size() == 2; }, 6) && ms_since(start) > 1'400 && t.error.empty());
}
TEST("a device that stops while nobody records") {
    MicrophoneTest t;
    t.microphone->configure({ .keep_open = true });
    CHECK(t.opens(1));
    t.play(20);
    CHECK(t.opens(1) && run_until([&] { return t.opened().size() == 2; }, 3));
    CHECK(!run_until([&] { return t.opened().size() > 2; }, 1));  // The new one has more time for its first sound.
}
TEST("a device that gives only zeros while nobody records") {
    MicrophoneTest t;
    t.microphone->configure({ .keep_open = true });
    CHECK(t.opens(1));
    t.play(6000, 0);
    CHECK(run_until([&] { return t.opened().size() == 2; }, 1.2) && t.opens(2));
    t.play(6000, 0);  // It is a mute switch, so the next attempt comes later.
    CHECK(!run_until([&] { return t.opened().size() > 2; }, 0.9));
    t.play(5000, 0);
    CHECK(run_until([&] { return t.opened().size() == 3; }, 1.2) && t.opens(3));
    t.play(100);  // It has sound from its start, so the next zeros are a fault again.
    CHECK(!run_until([&] { return t.opened().size() > 3; }, 0.9));
    t.play(6000, 0);
    CHECK(run_until([&] { return t.opened().size() == 4; }, 1.2) && t.error.empty());
}
TEST("a recording of only zeros") {
    MicrophoneTest t;
    t.microphone->configure({ .keep_open = true });
    CHECK(t.opens(1));
    t.play(200);
    auto l = t.listen(100ms);
    t.play(1200, 0);
    l.reset();
    CHECK(t.opens(2));  // The next recording gets a fresh device.
    for (const int sound : { 300, 0 }) {
        l = t.listen();
        t.play(sound);  // Some sound, and a short press without a sound: the device stays.
        t.play(sound ? 1200 : 300, 0);
        l.reset();
        CHECK(!run_until([&] { return t.opened().size() > 2; }, 0.05) && t.microphone->open());
    }
    MicrophoneTest headset;  // It starts slowly, so the next recording needs the device that runs.
    headset.s->inputs = { { device("bt", true) }, "bt" };
    headset.microphone->configure({ .keep_open = true });
    l = headset.listen();
    CHECK(headset.opens(1));
    headset.play(2000, 0);
    l.reset();
    CHECK(!run_until([&] { return !headset.microphone->open(); }, 0.05));
}
TEST("the lid closes during a recording") {
    MicrophoneTest t;
    t.s->inputs  = { { device("bi", false, true), device("usb") }, "bi" };
    const auto l = t.listen();
    CHECK(t.opens(1) && t.opened().back() == "bi");
    t.change({ t.s->inputs.devices, "bi", true });
    CHECK(t.opens(2) && t.opened().back() == "usb");
    t.play(100);
    CHECK(run_until([&] { return t.blocks > 0; }) && t.error.empty());
}
TEST("the microphone of a headset does not stay open") {
    MicrophoneTest t;
    t.s->inputs = { { device("bt", true) }, "bt" };
    t.microphone->configure({ .keep_open = true });
    CHECK(!run_until([&] { return t.microphone->open(); }, 0.1) && t.error.empty());
    auto l = t.listen();
    CHECK(t.opens(1));
    l.reset();
    CHECK(!run_until([&] { return !t.microphone->open(); }, 0.1));  // The next recording can start fast.
    l = t.listen();
    CHECK(t.opened().size() == 1 && t.microphone->open());
}
TEST("a microphone that does not start") {
    MicrophoneTest t;
    t.s->inputs = { { device("bi", false, true), device("usb") }, "usb" };
    t.s->broken = { "usb" };
    auto l      = t.listen();
    CHECK(t.opens(2) && t.opened() == std::vector<std::string>{ "usb", "bi" } && t.error.empty());
    l.reset();
    { const std::lock_guard g(t.s->lock); t.s->broken = { "usb", "bi" }; }
    l = t.listen();
    CHECK(run_until([&] { return t.error == "bi is broken"; }));
    { const std::lock_guard g(t.s->lock); t.s->broken.clear(); }
    CHECK(run_until([&] { return t.microphone->open(); }));  // It tries again after 250 ms.
    l.reset();
    t.change({});
    CHECK(run_until([&] { return t.microphone->inputs().devices.empty(); }));
    CHECK(!t.microphone->listen(0ms, [](const AudioBlock &) {}));
}
TEST("the list of the devices of this Mac") {
    // This reads properties only. No device starts.
    const auto all = input_devices();
    for (const auto & d : all) CHECK(!d.uid.empty() && !d.name.empty() && !d.uid.starts_with(kOwnDevice));
    if (const auto d = default_input_device()) CHECK(std::ranges::contains(all, *d));
}

TEST("the folder of the recordings") {
    const TempFolder dir;
    const std::string folder = dir / "recordings";
    const auto        pcm    = tone(100, 16'000, 1000);
    for (const int id : { 9, 10, 2 }) CHECK(save_recording(folder, id, pcm) == 2044u);
    CHECK(!save_recording(folder, 0, pcm) && !save_recording(folder, 3, {}));
    // These files are not recordings.
    const std::string_view others[] = { "notes.txt", "a.wav", ".wav", "rec-.wav", "rec-012.wav", "rec--1.wav", "rec-0.wav", "rec-3.wav.wav", "rec-3", "rec-3.WAV", "rec-99999999999999999999.wav" };
    for (const auto name : others) spit(std::format("{}/{}", folder, name), "x");
    CHECK(::symlink("/etc/hosts", (folder + "/rec-1.wav").c_str()) == 0);
    CHECK(trim_recordings(folder).empty());
    CHECK(trim_recordings(folder, 4100) == std::vector<std::string>{ "rec-2.wav" });
    CHECK(trim_recordings(folder, 0) == std::vector<std::string>({ "rec-9.wav", "rec-10.wav" }) && list_folder(folder).size() == std::size(others) + 1);
    CHECK(save_recording(folder, 20, pcm, 48'000) && AudioReader::open(folder + "/rec-20.wav")->rate() == 48'000);
    // The disk becomes full in the header, or after it.
    ::signal(SIGXFSZ, SIG_IGN);
    rlimit old{};
    CHECK(::getrlimit(RLIMIT_FSIZE, &old) == 0);
    for (const rlim_t bytes : { 10, 1'000 }) {
        const rlimit small{ .rlim_cur = bytes, .rlim_max = old.rlim_max };
        CHECK(::setrlimit(RLIMIT_FSIZE, &small) == 0);
        const auto size = save_recording(folder, 21, pcm);
        CHECK(::setrlimit(RLIMIT_FSIZE, &old) == 0);
        CHECK(!size && !file_exists(folder + "/rec-21.wav"));
    }
}

}  // namespace cex
