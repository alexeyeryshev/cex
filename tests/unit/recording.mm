// The recording: sizes, time stamps, layers, and complete movies from synthetic frames and sound. No test records the screen.
#include "base/apple.h"
#include "check.hpp"
#include "recording/editor.hpp"
#include "recording/session.hpp"
#include "recording/setup.hpp"

#import <AVFoundation/AVFoundation.h>
#import <AppKit/AppKit.h>
#include <atomic>
#include <cmath>
#include <csignal>
#include <numbers>
#include <ranges>
#include <sys/resource.h>

namespace cex {
namespace {

using namespace std::chrono_literals;
using namespace cex::rec;

using Sample = Cf<CMSampleBufferRef>;

CMTime cm(Nanos t) { return CMTimeMake(t.count(), 1'000'000'000); }

// A frame that shows its number as eight black or white columns, so that a decoded frame tells which one it is.
Sample frame(Pixels size, int number, Nanos at) {
    CVPixelBufferRef pixels = nullptr;
    CVPixelBufferCreate(nullptr, static_cast<size_t>(size.w), static_cast<size_t>(size.h), kCVPixelFormatType_32BGRA, (__bridge CFDictionaryRef)@{ (id)kCVPixelBufferIOSurfacePropertiesKey : @{} }, &pixels);
    CVPixelBufferLockBaseAddress(pixels, 0);
    auto * const row0   = static_cast<uint32_t *>(CVPixelBufferGetBaseAddress(pixels));
    const size_t stride = CVPixelBufferGetBytesPerRow(pixels) / 4;
    for (int x = 0; x < size.w; ++x) row0[x] = number >> (x * 8 / size.w) & 1 ? 0xffffffff : 0xff000000;
    for (int y = 1; y < size.h; ++y) std::copy_n(row0, size.w, row0 + static_cast<size_t>(y) * stride);
    CVPixelBufferUnlockBaseAddress(pixels, 0);
    CMVideoFormatDescriptionRef format = nullptr;
    CMVideoFormatDescriptionCreateForImageBuffer(nullptr, pixels, &format);
    const CMSampleTimingInfo timing{ kCMTimeInvalid, cm(at), kCMTimeInvalid };
    CMSampleBufferRef        out = nullptr;
    CMSampleBufferCreateReadyWithImageBuffer(nullptr, pixels, format, &timing, &out);
    CFRelease(format), CVPixelBufferRelease(pixels);
    return Sample(out);
}
// 20 ms of a tone in stereo.
constexpr Nanos kTone = 20ms;
Sample          tone(float loudness, Nanos at) {
    constexpr size_t                  n = 960;
    std::array<float, 2 * n>          data;
    const AudioStreamBasicDescription pcm{ 48000, kAudioFormatLinearPCM, kAudioFormatFlagIsFloat | kAudioFormatFlagIsPacked, 8, 1, 8, 2, 32, 0 };
    for (size_t i = 0; i < 2 * n; ++i) data[i] = loudness * std::sin(static_cast<float>(i / 2) * 2 * std::numbers::pi_v<float> * 500 / 48000);
    CMBlockBufferRef            block  = nullptr;
    CMAudioFormatDescriptionRef format = nullptr;
    CMSampleBufferRef           out    = nullptr;
    CMBlockBufferCreateWithMemoryBlock(nullptr, nullptr, sizeof data, nullptr, nullptr, 0, sizeof data, kCMBlockBufferAssureMemoryNowFlag, &block);
    CMBlockBufferReplaceDataBytes(data.data(), block, 0, sizeof data);
    CMAudioFormatDescriptionCreate(nullptr, &pcm, 0, nullptr, 0, nullptr, nullptr, &format);
    CMAudioSampleBufferCreateReadyWithPacketDescriptions(nullptr, block, format, n, cm(at), nullptr, &out);
    CFRelease(block), CFRelease(format);
    return Sample(out);
}
// The writer refuses samples while the encoder is busy, as in a real recording. A test wants all of them.
bool add(MovieWriter & movie, Track track, const Sample & sample) {
    for (int i = 0; i < 2000; ++i) {
        const auto added = movie.add(track, sample.get());
        if (!CHECK(added)) return false;
        if (*added) return true;
        ::usleep(1000);
    }
    return CHECK(!"the movie takes the sample");
}

struct Picture {
    double time;
    int    number;
    bool   label;  // The dark label of a shortcut covers the white lower edge.
};
struct SoundTrack {
    std::string        name;
    std::vector<float> loudness;  // Of each 10 ms of the movie.
    // The part of this time with a tone.
    [[nodiscard]] double loud(double from, double to) const {
        const auto at   = [&](double t) { return static_cast<ptrdiff_t>(std::min(t * 100, static_cast<double>(loudness.size()))); };
        const auto part = std::span(loudness).subspan(static_cast<size_t>(at(from)), static_cast<size_t>(at(to) - at(from)));
        return static_cast<double>(std::ranges::count_if(part, [](float v) { return v > 0.1f; })) / ((to - from) * 100);
    }
};
struct Movie {
    double               seconds = 0;
    Pixels               size;
    std::string          codec;
    std::vector<Picture> pictures;
    std::vector<SoundTrack> sounds;
};
Picture read_picture(CVPixelBufferRef pixels, double time) {
    CVPixelBufferLockBaseAddress(pixels, kCVPixelBufferLock_ReadOnly);
    const size_t w = CVPixelBufferGetWidth(pixels), h = CVPixelBufferGetHeight(pixels);
    const auto   bright = [&](size_t x, size_t y) { return static_cast<const uint8_t *>(CVPixelBufferGetBaseAddress(pixels))[y * CVPixelBufferGetBytesPerRow(pixels) + x * 4 + 1] > 127; };
    Picture      out{ .time = time, .number = 0, .label = !bright(w * 15 / 32, h * 23 / 25) };
    for (size_t i = 0; i < 8; ++i) out.number |= bright((i * 2 + 1) * w / 16, h / 2) << i;
    CVPixelBufferUnlockBaseAddress(pixels, kCVPixelBufferLock_ReadOnly);
    return out;
}
// Waits for a completion handler of macOS.
template <class T, class Ask> T answer(Ask ask) {
    const auto got = std::make_shared<std::optional<T>>();
    ask(^(T value, NSError *) { on_main([got, value] { *got = value; }); });
    CHECK(run_until([&] { return got->has_value(); }));
    return got->value_or(T{});
}
Movie read_movie(const std::string & path) {
    using Tracks = NSArray<AVAssetTrack *> *;
    Movie              out;
    AVURLAsset * const asset = [AVURLAsset URLAssetWithURL:ns_url(path) options:nil];
    const Tracks       video = answer<Tracks>([&](auto done) { [asset loadTracksWithMediaType:AVMediaTypeVideo completionHandler:done]; });
    const Tracks       audio = answer<Tracks>([&](auto done) { [asset loadTracksWithMediaType:AVMediaTypeAudio completionHandler:done]; });
    if (!CHECK(video.count == 1)) return out;
    out.seconds = CMTimeGetSeconds(asset.duration);
    out.size    = { static_cast<int>(video[0].naturalSize.width), static_cast<int>(video[0].naturalSize.height) };
    const auto four = CFSwapInt32HostToBig(CMFormatDescriptionGetMediaSubType((__bridge CMFormatDescriptionRef)video[0].formatDescriptions[0]));
    out.codec       = std::string(reinterpret_cast<const char *>(&four), 4);

    const auto samples = [&](AVAssetTrack * track, NSDictionary * settings, auto each) {
        AVAssetReader * const            reader = [AVAssetReader assetReaderWithAsset:asset error:nil];
        AVAssetReaderTrackOutput * const output = [AVAssetReaderTrackOutput assetReaderTrackOutputWithTrack:track outputSettings:settings];
        [reader addOutput:output];
        [reader startReading];
        while (const Sample s{ [output copyNextSampleBuffer] }) each(s.get(), CMTimeGetSeconds(CMSampleBufferGetOutputPresentationTimeStamp(s.get())));
        CHECK(reader.status == AVAssetReaderStatusCompleted);
    };
    samples(video[0], @{ (id)kCVPixelBufferPixelFormatTypeKey : @(kCVPixelFormatType_32BGRA) }, [&](CMSampleBufferRef s, double time) {
        if (const auto pixels = CMSampleBufferGetImageBuffer(s)) out.pictures.push_back(read_picture(pixels, time));
    });
    for (AVAssetTrack * track in audio) {
        SoundTrack sound;
        using Items = NSArray<AVMetadataItem *> *;
        for (AVMetadataItem * item in answer<Items>([&](auto done) { [track loadMetadataForFormat:AVMetadataFormatISOUserData completionHandler:done]; }))
            if ([item.commonKey isEqualToString:AVMetadataCommonKeyTitle]) sound.name = str(item.stringValue);
        std::vector<float> all;
        samples(track, @{ AVFormatIDKey : @(kAudioFormatLinearPCM), AVLinearPCMIsFloatKey : @YES, AVLinearPCMBitDepthKey : @32, AVNumberOfChannelsKey : @1, AVSampleRateKey : @48000 }, [&](CMSampleBufferRef s, double time) {
            const auto   block = CMSampleBufferGetDataBuffer(s);
            const size_t n = CMBlockBufferGetDataLength(block) / 4, at = static_cast<size_t>(std::max(std::llround(time * 48000), 0ll));
            all.resize(std::max(all.size(), at + n));
            CMBlockBufferCopyDataBytes(block, 0, n * 4, all.data() + at);
        });
        for (size_t i = 0; i + 480 <= all.size(); i += 480) sound.loudness.push_back(std::ranges::max(std::span(all).subspan(i, 480) | std::views::transform([](float v) { return std::abs(v); })));
        out.sounds.push_back(std::move(sound));
    }
    return out;
}
bool near(double a, double b, double far) { return std::abs(a - b) <= far; }

// Runs a task to its end.
template <class T> T wait(Task<T> task) {
    std::optional<T> out;
    start([](Task<T> t, std::optional<T> & to) -> Task<> { to = co_await std::move(t); }(std::move(task), out));
    CHECK(run_until([&] { return out.has_value(); }, 60));
    return std::move(*out);
}

}  // namespace

TEST("movie sizes") {
    const struct {
        Pixels source;
        int    max;
        Pixels want;
    } cases[] = {
        { { 10, 200 }, 100, { 36, 100 } }, { { 10, 50 }, 100, { 36, 100 } },   { { 10, 49 }, 100, { 36, 100 } },         { { 10, 200 }, 101, { 36, 100 } }, { { 20, 40 }, 100, { 36, 72 } },
        { { 200, 10 }, 100, { 720, 36 } }, { { 200, 10 }, 20, { 400, 20 } },   { { 100, 100 }, 20, { 20, 20 } },         { { 100, 100 }, 1, { 1, 1 } },     { { 1920, 1080 }, 720, { 1280, 720 } },
        { { 10, 20 }, 0, { 36, 72 } },     { { 10000, 10 }, 0, { 16384, 36 } }, { { 0, 100 }, 100, { 0, 0 } },           { { 100, 0 }, 100, { 0, 0 } },     { { 1512, 982 }, 0, { 1512, 982 } },
    };
    for (const auto & c : cases) CHECK(fit_size(c.source, c.max) == c.want);

    using enum VideoCodec;
    CHECK(playable_size({ 5120, 2880 }, h264) == Pixels(3840, 2160));
    CHECK(playable_size({ 2880, 5120 }, h264) == Pixels(2160, 3840));
    CHECK(playable_size({ 1920, 1080 }, h264) == Pixels(1920, 1080));
    CHECK(playable_size({ 5120, 2880 }, hevc) == Pixels(5120, 2880));
    const Pixels wide = playable_size({ 10000, 5000 }, hevc);
    CHECK(wide.w <= 8192 && wide.h <= 4320 && wide.w % 2 == 0 && wide.h % 2 == 0);

    CHECK_EQ(bit_rate({ 1920, 1080 }, 60, h264), 19'906'560);
    CHECK_EQ(bit_rate({ 1920, 1080 }, 60, hevc), 12'441'600);
    CHECK_EQ(bit_rate({ 320, 200 }, 30, h264), 2'000'000);
    CHECK_EQ(bit_rate({ 3840, 2160 }, 60, h264), 40'000'000);
}

TEST("pauses") {
    Pauses p;
    CHECK(p.movie_time(10s) == 10s);
    p.begin(10s);
    CHECK(p.active() && p.contains(10s) && !p.contains(9s));
    CHECK(p.movie_time(14s) == 10s);
    p.begin(12s);  // Nothing: there is a pause already.
    p.end(15s);
    CHECK(!p.active() && p.contains(14s) && !p.contains(15s));
    CHECK(p.movie_time(12s) == 10s && p.movie_time(16s) == 11s);
    p.begin(20s), p.end(21s);
    CHECK(p.movie_time(30s) == 24s && p.movie_time(5s) == 5s);
}

TEST("a movie with sound and a pause") {
    const TempFolder dir;
    const auto       path  = dir / "movies/demo.mp4";
    const Nanos      start = host_now() - 4s;
    auto             made  = MovieWriter::create(path, { .size = { 320, 200 }, .frame_rate = 30, .system_audio = true, .microphone = true });
    if (!CHECK(made)) return;
    MovieWriter & movie = **made;
    CHECK(!*movie.add(Track::system, tone(0.5f, start - 100ms).get()));  // No sound before the first frame.
    CHECK(movie.time(host_now()) == 0s && !movie.first_frame());

    // Two seconds, a pause of one second, and one second more.
    for (int i = 0; i < 120; ++i) {
        const Nanos at = start + i * Nanos(1s) / 30;
        if (i == 60) movie.pause(start + 2s);
        if (i == 90) movie.resume(start + 3s);
        const bool paused = i >= 60 && i < 90;
        if (paused) CHECK(!*movie.add(Track::video, frame({ 320, 200 }, i, at).get()));
        else add(movie, Track::video, frame({ 320, 200 }, i, at));
    }
    for (Nanos t{}; t < 4s; t += kTone) {
        const bool paused = t >= 2s && t < 3s;
        // A tone after 0.5 s and after 3.5 s, and no other sound.
        const auto sound = tone((t >= 500ms && t < 1s) || t >= 3500ms ? 0.5f : 0, start + t);
        if (paused) CHECK(!*movie.add(Track::system, sound.get()));
        else add(movie, Track::system, sound);
    }
    CHECK(movie.level(Track::system) > 0.5f && movie.level(Track::microphone) == 0);
    CHECK(movie.first_frame() == start);
    movie.pause(start + 4s);
    CHECK(movie.time(host_now()) == 3s && movie.level(Track::system) == 0);
    CHECK(list_folder(dir / "movies").size() == 1 && !file_exists(path));  // Only the hidden folder.
    CHECK(movie.finish());
    made->reset();
    CHECK(list_folder(dir / "movies").size() == 1 && file_exists(path));

    const Movie m = read_movie(path);
    CHECK(m.size == Pixels(320, 200));
    CHECK_EQ(m.codec, "avc1");
    CHECK(near(m.seconds, 3, 0.03));
    CHECK_EQ(m.pictures.size(), 90u);
    for (size_t i = 0; i < m.pictures.size(); ++i) {
        CHECK_EQ(m.pictures[i].number, static_cast<int>(i < 60 ? i : i + 30));
        CHECK(near(m.pictures[i].time, static_cast<double>(i) / 30, 0.002));
    }
    if (!CHECK_EQ(m.sounds.size(), 1u)) return;  // Nobody spoke into the microphone.
    const SoundTrack & sound = m.sounds[0];
    CHECK_EQ(sound.name, "System audio");
    CHECK(near(static_cast<double>(sound.loudness.size()) / 100, 3, 0.04));
    CHECK(sound.loud(0, 0.48) == 0 && sound.loud(0.52, 0.98) > 0.95 && sound.loud(1.05, 2.45) == 0 && sound.loud(2.55, 2.95) > 0.9);
}

TEST("a mute, a microphone with its own clock, and lost sound") {
    const TempFolder dir;
    const auto       path = dir / "demo.mp4";
    auto             made = MovieWriter::create(path, { .size = { 320, 200 }, .frame_rate = 30, .codec = VideoCodec::hevc, .system_audio = true, .microphone = true });
    if (!CHECK(made)) return;
    MovieWriter & movie = **made;
    const Nanos   start = host_now();
    for (int i = 0; i < 60; ++i) add(movie, Track::video, frame({ 320, 200 }, i, start + i * Nanos(1s) / 30));
    // The microphone is 100 s ahead, and loses some sound. The system audio is off between 0.5 s and 1 s.
    const Nanos shift = host_now() - start + 100s;
    for (Nanos t{}; t < 2s; t += kTone) {
        if (t == 500ms) movie.mute(Track::system, true);
        if (t == 1s) movie.mute(Track::system, false);
        const auto system = tone(0.5f, start + t);
        add(movie, Track::system, system);
        CHECK((movie.level(Track::system) == 0) == (t >= 500ms && t < 1s));
        if (t < 600ms || t > 900ms) add(movie, Track::microphone, tone(t < 1500ms ? 0 : 0.5f, start + shift + t));
    }
    movie.pause(start + 2s);
    CHECK(movie.finish());
    const Movie m = read_movie(path);
    CHECK_EQ(m.codec, "hvc1");
    CHECK_EQ(m.pictures.size(), 60u);
    CHECK(near(m.seconds, 2, 0.03));
    if (!CHECK_EQ(m.sounds.size(), 2u)) return;
    CHECK_EQ(m.sounds[0].name, "System audio");
    CHECK_EQ(m.sounds[1].name, "Microphone");
    CHECK(m.sounds[0].loud(0.05, 0.48) > 0.95 && m.sounds[0].loud(0.55, 0.95) == 0 && m.sounds[0].loud(1.05, 1.95) > 0.95);
    CHECK(m.sounds[1].loud(0, 1.4) == 0 && m.sounds[1].loud(1.6, 1.95) > 0.95);
}

TEST("a still picture until the end") {
    const TempFolder dir;
    const auto       path  = dir / "demo.mp4";
    const Nanos      start = host_now() - 5s;
    auto             made  = MovieWriter::create(path, { .size = { 320, 200 } });
    if (!CHECK(made)) return;
    // ScreenCaptureKit sends a frame only after a change.
    add(**made, Track::video, frame({ 320, 200 }, 1, start));
    add(**made, Track::video, frame({ 320, 200 }, 2, start + 500ms));
    CHECK(!*(*made)->add(Track::video, frame({ 320, 200 }, 3, start + 500ms).get()));  // The time must grow.
    (*made)->pause(start + 4s);
    CHECK((*made)->finish());
    const Movie m = read_movie(path);
    CHECK(near(m.seconds, 4, 0.02));
    CHECK(m.pictures.size() == 2 && m.pictures[1].number == 2 && near(m.pictures[1].time, 0.5, 0.002));
}

TEST("movies that cannot be saved") {
    const TempFolder dir;
    const auto       error = [&](const std::string & path, auto change) {
        auto movie = MovieWriter::create(path, { .size = { 320, 200 } });
        if (!movie) return movie.error().message;
        change(**movie);
        const auto saved = (*movie)->finish();
        return saved ? std::string() : saved.error().message;
    };
    const auto one_frame = [](MovieWriter & m) { add(m, Track::video, frame({ 320, 200 }, 1, host_now())); };
    CHECK_EQ(error(dir / "none.mp4", [](MovieWriter &) {}), "No video frames were captured");
    CHECK_EQ(error(dir.path, one_frame), "Recording output path is a directory or symlink");
    CHECK(::symlink("/etc/hosts", (dir / "link.mp4").c_str()) == 0);
    CHECK_EQ(error(dir / "link.mp4", one_frame), "Recording output path is a directory or symlink");
    CHECK(write_file(dir / "old.mp4", "old"));
    CHECK(error(dir / "old.mp4", one_frame).starts_with("Failed to save recording: "));
    CHECK_EQ(*read_file(dir / "old.mp4"), "old");
    CHECK(error("/dev/null/x.mp4", one_frame).starts_with("Failed to create output directory: "));
    CHECK(MovieWriter::create(dir / "cancelled.mp4", { .size = { 320, 200 } }));
    CHECK_EQ(list_folder(dir.path).size(), 2u);  // No movie and no hidden folder stays.
}

namespace {

// A stream that sends the frames of the test.
struct FakeStream final : Stream {
    struct Wire {
        Result<Source>                     source = Source{ { 100, 50, 160, 100 }, { 320, 200 }, true };
        Result<>                           started;
        RecordingOptions                   options;
        Pixels                             size;
        Fn<void(Track, CMSampleBufferRef)> sample;
        Fn<void(Error)>                    stopped;
        Fn<void(LayerEvent)>               input;
        std::atomic<int>                   stops = 0;  // Each session stops its stream on a worker thread.
        int                                looks = 0;  // For new windows of the app.
    };
    explicit FakeStream(std::shared_ptr<Wire> w) : wire(std::move(w)) {}
    Task<Result<Source>> find(const RecordingTarget &, const RecordingOptions &) override {
        co_await sleep(1ms);
        co_return wire->source;
    }
    Task<Result<>> start(const RecordingOptions & o, Pixels size, Fn<void(Track, CMSampleBufferRef)> sample, Fn<void(Error)> stopped) override {
        wire->options = o, wire->size = size, wire->sample = std::move(sample), wire->stopped = std::move(stopped);
        co_return wire->started;
    }
    void                  show_windows() override { ++wire->looks; }
    void                  stop() override { ++wire->stops; }
    std::shared_ptr<Wire> wire;

    static RecorderSystem system(const std::shared_ptr<Wire> & wire) {
        return { [wire] { return std::make_unique<FakeStream>(wire); },
                 [wire](bool clicks, bool keys, Fn<void(LayerEvent)> f) {
                     wire->input = clicks || keys ? std::move(f) : nullptr;
                     return Subscription(std::shared_ptr<void>(nullptr, [wire](void *) { wire->input = nullptr; }));
                 } };
    }
    static void send_frame(const Wire & wire, int number) { wire.sample(Track::video, frame(wire.size, number, host_now()).get()); }
};
// A recorder with its result.
struct Rig {
    std::shared_ptr<FakeStream::Wire> wire = std::make_shared<FakeStream::Wire>();
    std::optional<ScreenRecorder>     recorder;
    std::vector<ScreenRecorder::State> states;
    std::string                       saved, error;
    std::vector<Subscription>         subscriptions;
    Rig() {
        recorder.emplace(FakeStream::system(wire));
        subscriptions.push_back(recorder->changed.connect([this] { states.push_back(recorder->state()); }));
        subscriptions.push_back(recorder->finished.connect([this](const std::string & path) { saved = path; }));
        subscriptions.push_back(recorder->failed.connect([this](const std::string & text) { error = text; }));
    }
    bool record(const std::string & path, const RecordingOptions & options = {}) {
        return recorder->start({}, options, path) && run_until([&] { return recorder->state() == ScreenRecorder::State::recording; });
    }
    void send_frame(int number) const { FakeStream::send_frame(*wire, number); }
    bool ends() const { return run_until([&] { return !recorder->active(); }); }
};
using enum ScreenRecorder::State;

}  // namespace

TEST("the recorder") {
    const TempFolder dir;
    Rig              rig;
    ScreenRecorder & r = *rig.recorder;
    CHECK(!r.pause() && !r.resume() && !r.stop() && !r.cancel() && r.elapsed() == 0ms);
    CHECK(rig.record(dir / "demo.mp4", { .frame_rate = 25, .max_height = 100, .microphone = true, .clicks = true, .shortcuts = true }));
    CHECK(rig.wire->options.frame_rate == 30 && rig.wire->options.microphone && rig.wire->size == Pixels(160, 100));
    CHECK(!r.start({}, {}, dir / "other.mp4"));
    rig.send_frame(1);
    run_until([] { return false; }, 0.1);
    rig.wire->input({ .kind = LayerEvent::Kind::click, .at = { 110, 60 } });
    rig.wire->input({ .kind = LayerEvent::Kind::click, .at = { 10, 60 } });  // Not in the area.
    rig.wire->input({ .kind = LayerEvent::Kind::key, .label = "⌘S" });
    CHECK(r.elapsed() >= 90ms && r.elapsed() < 1s);
    CHECK(r.pause() && !r.pause() && !rig.wire->input);
    const auto stands = r.elapsed();
    run_until([] { return false; }, 0.1);
    CHECK(r.elapsed() == stands);
    r.set_layers(false, true);
    CHECK(r.resume() && !r.resume() && rig.wire->input);
    rig.send_frame(2);
    run_until([] { return false; }, 0.05);
    CHECK(r.stop() && !r.stop() && !r.cancel() && r.state() == stopping);
    CHECK(rig.ends() && rig.wire->stops == 1);
    CHECK_EQ(rig.saved, dir / "demo.mp4");
    CHECK(rig.error.empty() && rig.states == std::vector{ starting, recording, paused, recording, stopping, idle });
    CHECK(r.first_frame_delay() > 0ms && r.first_frame_delay() < 2s);
    const Movie m = read_movie(rig.saved);
    CHECK(m.pictures.size() == 2 && m.seconds > 0.14 && m.seconds < 1);
    const auto layers = load_layers(rig.saved);
    if (!CHECK(layers) || !CHECK_EQ(layers->events.size(), 2u)) return;
    CHECK(layers->size == ui::Size(160, 100) && layers->clicks && layers->shortcuts);
    CHECK(layers->events[0].at == ui::Point(10, 10) && layers->events[0].time >= 0.09 && layers->events[0].time < 1);
    CHECK_EQ(layers->events[1].label, "⌘S");
}

TEST("a recording that fails or that nobody wants") {
    const TempFolder dir;
    const auto       path = dir / "demo.mp4";
    {  // The user has no permission.
        Rig rig;
        rig.wire->source = fail("Screen Recording permission is not granted");
        CHECK(rig.recorder->start({}, {}, path) && rig.ends());
        CHECK_EQ(rig.error, "Screen Recording permission is not granted");
        rig.wire->source  = Stream::Source{ {}, { 0, 0 }, true };
        CHECK(rig.recorder->start({}, {}, path) && rig.ends());
        CHECK_EQ(rig.error, "Computed output dimensions are empty");
        rig.wire->source  = Stream::Source{ {}, { 320, 200 }, false };
        rig.wire->started = fail("Failed to start screen capture: no");
        CHECK(rig.recorder->start({}, {}, path) && rig.ends());
        CHECK_EQ(rig.error, "Failed to start screen capture: no");
        CHECK(!rig.wire->options.microphone && rig.saved.empty());
    }
    {  // No frame arrives.
        Rig rig;
        CHECK(rig.record(path) && rig.recorder->stop() && rig.ends());
        CHECK_EQ(rig.error, "No video frames were captured");
    }
    {  // The stream ends on its own. The movie until then is good.
        Rig rig;
        CHECK(rig.record(path));
        rig.send_frame(1);
        rig.wire->stopped(Error{ "Screen capture stopped unexpectedly: gone" });
        CHECK(rig.ends() && rig.saved == path && rig.error.empty() && remove_file(path));
    }
    {  // A cancel at each moment.
        Rig rig;
        CHECK(rig.recorder->start({}, {}, path) && rig.recorder->cancel() && rig.recorder->state() == idle);
        CHECK(rig.recorder->start({}, {}, path) && rig.recorder->stop() && rig.recorder->state() == idle);
        CHECK(rig.record(path));
        rig.send_frame(1);
        CHECK(rig.recorder->cancel() && rig.recorder->state() == idle);
        CHECK(run_until([&] { return rig.wire->stops == 3 && list_folder(dir.path).empty(); }));
        CHECK(rig.error.empty() && rig.saved.empty());
    }
    {  // The app ends.
        Rig rig;
        CHECK(rig.record(path));
        rig.send_frame(1);
        rig.subscriptions.clear();
        rig.recorder.reset();
        CHECK(run_until([&] { return rig.wire->stops == 1 && list_folder(dir.path).empty(); }));
    }
}

TEST("the layers of a recording") {
    const TempFolder dir;
    const auto       movie = dir / "demo.mp4";
    using enum LayerEvent::Kind;
    CHECK(!load_layers(movie));
    const Layers all{ .size = { 640, 400.5f }, .camera = true, .clicks = true, .shortcuts = true,
                      .events = { { click, 0.25, { 10.5f, 20 }, {} }, { right_click, 1, {}, {} }, { key, 1.234, {}, "⇧⌘4" } } };
    CHECK(save_layers(movie, all));
    CHECK_EQ(*read_file(layers_path(movie)), "{\"version\":1,\"width\":640.00,\"height\":400.50,\"camera\":true,\"drawing\":false,\"clicks\":true,\"shortcuts\":true,"
                                             "\"events\":[{\"kind\":\"click\",\"t_ms\":250,\"button\":\"left\",\"x\":10.50,\"y\":20.00},"
                                             "{\"kind\":\"click\",\"t_ms\":1000,\"button\":\"right\",\"x\":0.00,\"y\":0.00},{\"kind\":\"key\",\"t_ms\":1234,\"label\":\"⇧⌘4\"}]}");
    const auto again = load_layers(movie);
    if (!CHECK(again) || !CHECK_EQ(again->events.size(), 3u)) return;
    CHECK(again->size == all.size && again->camera && !again->drawing && again->clicks && again->shortcuts);
    CHECK(again->events[0].at == ui::Point(10.5f, 20) && again->events[1].kind == right_click && again->events[2].label == "⇧⌘4" && near(again->events[2].time, 1.234, 1e-6));

    const auto load = [&](std::string_view text) {
        CHECK(write_file(layers_path(movie), text));
        return load_layers(movie);
    };
    for (const std::string_view bad : { "", "[]", "null", "{\"version\":1", "\"x\"" }) CHECK(!load(bad));
    // Files of other versions, and damaged events.
    const auto old = load(R"({"captured":{"clicks":true},"width":-1,"height":1e99,"events":[
        {"kind":"click","t":2.5,"x":1,"y":2},{"kind":"click","t":1.5,"x":3,"y":4},{"kind":"click","t":-1,"x":1,"y":2},{"kind":"click","t":1e300,"x":1,"y":2},
        {"kind":"click","t":1,"x":1},{"kind":"click","t":1,"x":"1","y":true},{"kind":"key","t":1},{"kind":"key","t":1,"label":""},{"kind":"scroll","t":1},7,null,{}]})");
    if (!CHECK(old)) return;
    CHECK(old->clicks && !old->shortcuts && old->size == ui::Size());
    CHECK(old->events.size() >= 2 && old->events.back().time == 2.5);
    CHECK(load(std::format(R"({{"events":[{{"kind":"key","t":1,"label":"{}"}}]}})", std::string(65, 'x')))->events.empty());
    CHECK(!load(std::string((1 << 20) + 1, ' ')));
    CHECK(remove_file(layers_path(movie)) && ::symlink("/etc/hosts", layers_path(movie).c_str()) == 0);
    CHECK(!load_layers(movie) && !save_layers(movie, all));
}

TEST("the text of a shortcut") {
    constexpr KeyCode kS = 1;
    const struct {
        KeyCode     key;
        Mods        mods;
        const char * want;
    } cases[] = {
        { kS, mod::left_cmd, "⌘S" },          { kS, mod::left_shift | mod::left_cmd, "⇧⌘S" },  { kS, 0, "" },           { kS, mod::left_shift, "" },
        { kS, mod::left_opt, "" },            { kS, mod::left_ctrl | mod::left_opt, "⌃⌥S" },   { key::escape, 0, "Esc" },   { key::enter, 0, "Return" },
        { key::left, mod::left_cmd, "⌘Left" },    { key::space, mod::left_cmd, "" },                    { 117, 0, "FwdDel" },        { 200, 0, "" },
    };
    for (const auto & c : cases) CHECK_EQ(shortcut_label(c.key, c.mods), c.want);
}

// --- The editor -------------------------------------------------------------------------------------------------

namespace {

// Two seconds with 60 numbered frames. The system audio has a tone in the first second, and the microphone in the second one.
void make_movie(const std::string & path, Pixels size = { 320, 200 }) {
    const Nanos start = host_now();
    auto        made  = MovieWriter::create(path, { .size = size, .frame_rate = 30, .system_audio = true, .microphone = true });
    if (!CHECK(made)) return;
    for (int i = 0; i < 60; ++i) add(**made, Track::video, frame(size, i, start + i * Nanos(1s) / 30));
    for (Nanos t{}; t < 2s; t += kTone) {
        add(**made, Track::system, tone(t < 1s ? 0.4f : 0, start + t));
        add(**made, Track::microphone, tone(t < 1s ? 0 : 0.8f, start + t));
    }
    (*made)->pause(start + 2s);
    CHECK((*made)->finish());
}
// One white picture for three seconds.
void make_still_movie(const std::string & path) {
    const Nanos start = host_now() - 3s;
    auto        made  = MovieWriter::create(path, { .size = { 320, 200 }, .frame_rate = 30 });
    if (!CHECK(made)) return;
    add(**made, Track::video, frame({ 320, 200 }, 255, start));
    (*made)->pause(start + 3s);
    CHECK((*made)->finish());
}
std::shared_ptr<Clip> open_clip(const std::string & path) {
    auto clip = wait(Clip::open(path));
    return CHECK(clip) ? *clip : nullptr;
}
std::string save(const Clip & clip, const Edits & edits, const std::string & to, const ExportOptions & options = {}) {
    double     last  = 0;
    const auto saved = wait(clip.save(edits, options, to, [&](double v) { CHECK(v >= last && v <= 1), last = v; }, {}));
    return saved ? std::string() : saved.error().message;
}

}  // namespace

TEST("numbers of an export") {
    CHECK(export_size({ 1920, 1080 }, 0) == Pixels(1920, 1080) && export_size({ 1920, 1080 }, 1920) == Pixels(1920, 1080));
    CHECK(export_size({ 1920, 1080 }, 1280) == Pixels(1280, 720) && export_size({ 1080, 1920 }, 480) == Pixels(270, 480) && export_size({ 4000, 20 }, 480) == Pixels(480, 16));
    const ClipInfo clip{ .bytes = 1'230'000, .size = { 880, 462 }, .seconds = 4.5 };
    CHECK_EQ(estimate_label(export_bytes(clip, clip.unchanged(), {})), "~1.23 MB");
    CHECK_EQ(estimate_label(export_bytes(clip, { .start = 0.9, .end = 3.6 }, { .quality = 0.7 })), "~517 KB");
    CHECK_EQ(estimate_label(export_bytes(clip, clip.unchanged(), { .long_edge = 440 })), "~308 KB");
    CHECK_EQ(estimate_label(0), "…");
    CHECK_EQ(estimate_label(2'340'000'000), "~2.3 GB");

    const struct {
        std::vector<std::string> names;
        std::pair<int, int>      want;
    } cases[] = {
        { {}, { -1, -1 } },
        { { "System audio", "Microphone" }, { 1, 0 } },
        { { "Microphone" }, { 0, -1 } },
        { { "System audio" }, { -1, 0 } },
        { { "" }, { 0, -1 } },
        { { "", "" }, { 0, 1 } },
        { { "Desktop", "" }, { 1, 0 } },
        { { "", "My Voice", "" }, { 1, 0 } },
        { { "App", "Mic", "Mic 2" }, { 1, 0 } },
    };
    for (const auto & c : cases) CHECK(sound_tracks(c.names) == c.want);
}

TEST("a movie in the editor") {
    const TempFolder dir;
    const auto       path = dir / "demo.mp4";
    make_movie(path);
    CHECK(!wait(Clip::open(dir / "none.mp4")) && !wait(Clip::open(dir.path)) && write_file(dir / "text.mp4", "text") && !wait(Clip::open(dir / "text.mp4")));
    CHECK(::symlink(path.c_str(), (dir / "link.mp4").c_str()) == 0 && !wait(Clip::open(dir / "link.mp4")));
    const auto clip = open_clip(path);
    if (!clip) return;
    const ClipInfo & info = clip->info;
    CHECK(info.size == Pixels(320, 200) && near(info.seconds, 2, 0.03) && near(info.frame_rate, 30, 0.5) && info.microphone && info.system && !info.layers && info.bytes > 1000);
    CHECK(info.unchanged() == Edits{ .end = info.seconds });

    const auto film = wait(clip->film({ 0.25, 0.75, 1.25, 1.75 }, 0.02));
    CHECK(film.size() == 4 && std::ranges::all_of(film, [](const FilmPicture & p) { return p.image.pixels().h == 180; }));
    for (size_t i = 0; i < film.size(); ++i) CHECK(near(film[i].time, 0.25 + 0.5 * static_cast<double>(i), 0.05));
    CHECK(wait(clip->film({}, 1)).empty());
    const auto system = wait(clip->loudness(Track::system)), microphone = wait(clip->loudness(Track::microphone));
    CHECK(system.size() == 300 && std::ranges::max(system) == 1 && std::ranges::min(std::span(system).first(140)) > 0.9f && std::ranges::max(std::span(system).last(140)) < 0.01f);
    CHECK(microphone.size() == 300 && std::ranges::max(std::span(microphone).first(140)) < 0.01f && std::ranges::min(std::span(microphone).subspan(160, 120)) > 0.9f);
}

TEST("the export of a movie") {
    const TempFolder dir;
    const auto       path = dir / "demo.mp4", to = dir / "new.mp4";
    make_movie(path);
    const auto clip = open_clip(path);
    if (!clip) return;
    const Edits all = clip->info.unchanged();

    CHECK(write_file(to, "old") && save(*clip, all, to).empty());
    CHECK(*read_file(to) == *read_file(path));  // Without a change, the export is a copy.

    // Half a second in the middle. The sound becomes one track.
    Edits edits  = all;
    edits.start  = 0.5, edits.end = 1.5;
    edits.system = { .percent = 50 };
    CHECK_EQ(save(*clip, edits, to), "");
    Movie m = read_movie(to);
    CHECK(near(m.seconds, 1, 0.01) && m.size == Pixels(320, 200) && m.codec == "avc1");
    CHECK_EQ(m.pictures.size(), 30u);
    for (size_t i = 0; i < m.pictures.size(); ++i) CHECK(m.pictures[i].number == static_cast<int>(i) + 15 && near(m.pictures[i].time, static_cast<double>(i) / 30, 0.002));
    if (CHECK_EQ(m.sounds.size(), 1u)) {
        const auto loudness = [&](double t) { return m.sounds[0].loudness[static_cast<size_t>(t * 100)] / std::numbers::sqrt2; };  // AVFoundation joins two channels to one with this factor.
        CHECK(near(static_cast<double>(m.sounds[0].loudness.size()) / 100, 1, 0.05));
        CHECK(near(loudness(0.25), 0.2, 0.03) && near(loudness(0.75), 0.8, 0.05));
    }

    // Without the microphone, and smaller.
    edits            = all;
    edits.microphone = { .on = false };
    CHECK_EQ(save(*clip, edits, to, { .long_edge = 160, .quality = 0.25 }), "");
    m = read_movie(to);
    CHECK(m.size == Pixels(160, 100) && m.pictures.size() == 60 && near(m.seconds, 2, 0.03));
    CHECK(m.sounds.size() == 1 && m.sounds[0].loud(0.05, 0.95) > 0.95 && m.sounds[0].loud(1.1, 1.9) == 0);
    edits.system.percent = 0;
    CHECK_EQ(save(*clip, edits, to), "");
    CHECK(read_movie(to).sounds.empty());

    // The user cancels, or the folder does not exist.
    std::stop_source stop;
    CHECK(remove_file(to) && !wait(clip->save(edits, {}, to, [&](double) { stop.request_stop(); }, stop.get_token())));
    CHECK(!save(*clip, edits, dir / "none/new.mp4").empty() && !save(*clip, all, dir / "none/new.mp4").empty());
    // The disk is full. macOS then leaves a file of its own next to the movie.
    ::signal(SIGXFSZ, SIG_IGN);
    rlimit old{};
    CHECK(::getrlimit(RLIMIT_FSIZE, &old) == 0);
    const rlimit small{ .rlim_cur = 2'000, .rlim_max = old.rlim_max };
    CHECK(::setrlimit(RLIMIT_FSIZE, &small) == 0);
    const auto error = save(*clip, edits, to);
    CHECK(::setrlimit(RLIMIT_FSIZE, &old) == 0);
    CHECK(!error.empty());
    CHECK_EQ(list_folder(dir.path).size(), 1u);
}

TEST("the layers in an export") {
    const TempFolder dir;
    const auto       path = dir / "demo.mp4", to = dir / "new.mp4";
    using enum LayerEvent::Kind;
    make_still_movie(path);
    CHECK(save_layers(path, { .size = { 160, 100 }, .shortcuts = true, .events = { { click, 0.2, { 80, 50 }, {} }, { key, 1, {}, "⌘S" } } }));
    const auto clip = open_clip(path);
    if (!clip || !CHECK(clip->info.layers && clip->info.unchanged().layers.events.size() == 2)) return;

    // The label moves over a still picture, so the export needs more frames.
    Edits edits = clip->info.unchanged();
    CHECK_EQ(save(*clip, edits, to), "");
    Movie m = read_movie(to);
    CHECK(near(m.seconds, 3, 0.01) && m.pictures.size() > 27 && m.pictures.size() < 32);
    for (const Picture & p : m.pictures) CHECK(p.label == (p.time > 1.03 && p.time < 1.8) || near(p.time, 1.02, 0.03) || near(p.time, 1.83, 0.1));  // It appears and disappears slowly.
    CHECK(!m.pictures.front().label && !m.pictures.back().label);

    // A cut in the middle of the picture keeps the picture.
    edits.start = 1.2, edits.end = 1.5;
    CHECK_EQ(save(*clip, edits, to), "");
    m = read_movie(to);
    CHECK(near(m.seconds, 0.3, 0.01) && m.pictures.size() >= 8 && near(m.pictures.front().time, 0, 0.001) && std::ranges::all_of(m.pictures, &Picture::label));

    // Without the layers, one picture is enough.
    edits.layers.shortcuts = false;
    CHECK_EQ(save(*clip, edits, to), "");
    m = read_movie(to);
    CHECK(near(m.seconds, 0.3, 0.01) && m.pictures.size() == 1 && !m.pictures[0].label && m.pictures[0].number == 255);
}

namespace {

// A player without a picture and without sound. The test moves its time.
struct FakePlayer final : Player {
    struct State {
        FakePlayer * player = nullptr;
        double       speed = 0, time = -1;  // Speed 0 is a pause.
        bool         exact = false;
        Edits        volumes;
    };
    explicit FakePlayer(State & s) : state(s) { state.player = this; }
    void    play(double speed) override { state.speed = speed; }
    void    pause() override { state.speed = 0; }
    void    seek(double time, bool exact) override { state.time = time, state.exact = exact; }
    void    set_volumes(const Edits & edits) override { state.volumes = edits; }
    void    attach(ui::Window &, Fn<void(ui::Canvas &)>) override {}
    void    place(ui::Rect, float, bool) override {}
    State & state;
};

// The editor with a movie of two seconds, without a window.
struct Desk {
    static constexpr ui::Size kSize{ 920, 647 };
    static constexpr float    kRuler = kSize.h - 210, kLane = kSize.h - 148;

    TempFolder               dir;
    std::string              path = dir / "demo.mp4";
    SettingsStore            settings{ dir / "settings.json" };
    FakePlayer::State        player;
    std::vector<std::string> asked;   // What the editor wants from macOS.
    std::string              answer;  // Of the save panel.
    RecordingEditor          editor;
    ui::Stage                stage;

    Desk()
        : editor(settings,
                 { .player      = [this](const Clip &) { return std::make_unique<FakePlayer>(player); },
                   .choose_path = [this](const std::string & name, const std::string & folder) { return asked.push_back("choose " + folder + "/" + name), answer; },
                   .reveal      = [this](const std::string & file) { asked.push_back("reveal " + file); },
                   .quicktime   = [this](const std::string & file) { asked.push_back("quicktime " + file); },
                   .copy        = [this](const std::string & file) { return asked.push_back("copy " + file), true; } },
                 false),
          stage([this](ui::Ui & ui) { editor.draw(ui); }, kSize, ui::make_theme(true, false), 1) {
        make_movie(path, { 640, 400 });
        CHECK(save_layers(path, { .size = { 320, 200 }, .clicks = true, .events = { { LayerEvent::Kind::click, 0.2, { 80, 50 }, {} } } }));
        CHECK(editor.open(path) && run_until([&] { return player.time == 0; }));
        stage.advance(0.02);
    }
    static float x(double time) { return 18 + static_cast<float>(time / 2) * (kSize.w - 36); }
    void         click(double time) { stage.click({ x(time), kRuler }); }
    void         type(std::string key) { stage.key(0, 0, std::move(key)); }
    void         mouse(ui::Event::Kind kind, double time, float y, float dx = 0) { stage.send({ .kind = kind, .at = { x(time) + dx, y } }); }
    // The control that is above the others.
    bool press(std::string_view label) {
        const auto & all = stage.ui().nodes();
        const auto   it  = std::ranges::find(all | std::views::reverse, label, &ui::AxNode::label);
        if (it == all.rend()) return false;
        stage.send({ .kind = ui::Event::Kind::activate, .target = it->id });
        return true;
    }
    bool shows(std::string_view label) { return stage.advance(0.02), stage.find(label); }
    // The movie is at this time.
    bool at(double time, std::source_location where = std::source_location::current()) { return check::that(near(player.time, time, 0.004), std::format("{} is not {}", player.time, time), where); }
    bool waits_for(auto done) {
        return run_until([&] { return stage.advance(0.02), done(); });
    }
};

}  // namespace

TEST("the editor plays a movie") {
    using enum ui::Event::Kind;
    Desk         d;
    const auto & p = d.player;
    const double f = 1.0 / 30;
    CHECK(d.press("Play") && p.speed == 1 && d.shows("Pause") && !d.shows("Play"));
    p.player->moved(0.5);
    for (const double speed : { 1.5, 2.0, 0.5, 1.0 }) CHECK(d.press("Speed") && p.speed == speed);
    d.stage.key(key::space);
    CHECK(p.speed == 0 && d.shows("Play"));
    p.player->moved(0.9);  // Too late.
    CHECK(d.press("Next Frame") && d.at(0.5 + f) && p.exact && d.press("Previous Frame") && d.at(0.5));
    d.stage.key(key::right), d.at(0.5 + f), d.stage.key(key::left), d.at(0.5);
    d.stage.key(key::right, mod::left_shift), d.at(1.5), d.stage.key(key::right, mod::left_shift), d.at(2);
    d.type(","), d.at(2 - f), d.type("."), d.at(2);

    // At the end it starts again, and it stops there or plays without an end.
    CHECK(d.press("Play") && d.at(0) && p.speed == 1);
    p.player->ended();
    CHECK(d.at(2) && p.speed == 0 && d.shows("Play") && d.press("Play") && d.at(0) && d.press("Loop"));
    p.player->moved(1.999);
    CHECK(d.at(0) && p.speed == 1);

    // A drag on the timeline holds the movie.
    d.mouse(down, 0.5, Desk::kRuler);
    CHECK(d.at(0.5) && !p.exact && p.speed == 0);
    d.mouse(move, 1.2, Desk::kRuler), d.at(1.2);
    d.mouse(up, 1.2, Desk::kRuler), d.at(1.2);
    CHECK(p.exact && p.speed == 1 && d.press("Pause"));

    // The strip with single frames.
    d.type("p");
    CHECK(d.shows("Frame 37") && d.shows("Frame 34") && d.press("Frame 39") && d.at(38 * f) && d.shows("Frame 42") && d.press("Precision") && !d.shows("Frame 39"));

    // The zoom keeps the time in the middle, and the wheel moves it.
    d.click(1);
    CHECK(d.press("Zoom In") && d.shows("Zoom") && d.stage.find("Zoom")->value == "2");
    d.click(0), d.at(0.5), d.click(2), d.at(1.5);
    d.stage.send({ .kind = scroll, .at = { 400, Desk::kRuler }, .scroll = { 88.4f, 0 } });
    d.click(0), d.at(0.4);
    CHECK(d.press("Zoom Out") && d.stage.find("Zoom")->value == "1" && !d.stage.find("Zoom Out")->enabled);
}

TEST("the editor cuts a movie") {
    using enum ui::Event::Kind;
    Desk         d;
    const auto & p = d.player;
    CHECK(!d.shows("Reset"));
    d.click(0.5), d.type("i"), d.click(1.5), d.type("o");
    CHECK(d.shows("Reset"));
    d.click(1.9), d.at(1.5), d.click(0.1), d.at(0.5);

    // The ends move with the pointer, but not through each other. The time stays between them.
    d.mouse(down, 0.5, Desk::kLane, 4), d.mouse(move, 0.8, Desk::kLane, 4), d.at(0.8), d.mouse(up, 0.8, Desk::kLane, 4);
    d.click(1.5), d.at(1.5);
    d.mouse(down, 1.5, Desk::kLane, -6), d.mouse(move, 0.2, Desk::kLane, -6), d.at(0.9), d.mouse(up, 0.2, Desk::kLane, -6);
    d.click(0), d.at(0.8), d.click(2), d.at(0.9);
    d.mouse(down, 0.885, Desk::kLane), d.at(0.9), d.mouse(up, 0.885, Desk::kLane);  // A click next to an end is not a change.
    CHECK(d.press("Reset") && !d.shows("Reset"));
    d.click(2), d.at(2), d.type("i"), d.click(1.95), d.at(1.95), d.type("r"), d.click(0), d.at(0);

    CHECK(d.press("Audio") && d.press("Microphone") && !p.volumes.microphone.on && p.volumes.system.on && d.shows("System audio Volume"));
    d.stage.click(d.stage.find("System audio Volume")->rect.center());
    CHECK(near(p.volumes.system.percent, 50, 1) && d.shows("Reset"));
    d.stage.click({ 200, 200 });
    CHECK(!d.shows("System audio Volume"));
    d.type("r");
    CHECK(p.volumes == Edits{ .end = p.volumes.end, .layers = p.volumes.layers });

    // Escape closes one thing at a time.
    CHECK(d.press("Export") && d.press("Resolution") && d.shows("480 × 300"));
    d.stage.key(key::escape);
    CHECK(!d.shows("480 × 300") && d.shows("Resolution"));
    d.stage.key(key::escape);
    CHECK(!d.shows("Resolution") && d.editor.is_open());
    d.type("?");
    d.stage.key(key::escape);
    CHECK(d.editor.is_open());
    d.stage.key(key::escape);
    CHECK(run_until([&] { return !d.editor.is_open(); }));
}

TEST("the editor saves a movie") {
    Desk               d;
    const auto &       asked = d.asked;
    const std::string  folder = d.dir.path;
    // The clicks go into the copy. Without a change, the copy is the file.
    CHECK(d.press("Copy") && d.waits_for([&] { return !asked.empty(); }) && asked.back().ends_with("/demo.mp4") && asked.back() != "copy " + d.path);
    CHECK(d.shows("Copied") && remove_file(asked.back().substr(5)));
    CHECK(d.press("Layers") && d.stage.find("Clicks")->enabled && !d.stage.find("Camera")->enabled && d.press("Clicks"));
    d.stage.key(key::c, mod::left_cmd);
    CHECK_EQ(asked.back(), "copy " + d.path);
    CHECK(d.shows("Copied") && d.waits_for([&] { return d.stage.find("Copy") != nullptr; }));

    // A new name.
    const auto rename = [&](std::string_view from, std::string_view to, KeyCode end = key::enter) {
        CHECK(d.press(from) && d.shows("Name"));
        d.stage.type(to), d.stage.key(end);
        CHECK(!d.shows("Name"));
    };
    CHECK(write_file(d.dir / "taken.mp4", "x"));
    for (const auto bad : { "", " ", "a/b", "a:b", "..", "taken" }) rename("demo.mp4", bad);
    rename("demo.mp4", "New", key::escape);
    CHECK(d.shows("demo.mp4") && file_exists(d.path) && *read_file(d.dir / "taken.mp4") == "x");
    rename("demo.mp4", " Größe 1.mp4 ");
    d.path = d.dir / "Größe 1.mp4";
    CHECK(d.shows("Größe 1.mp4") && d.shows("Reset") && file_exists(d.path) && file_exists(layers_path(d.path)) && !file_exists(layers_path(d.dir / "demo.mp4")));

    // Other apps.
    CHECK(d.press("Send to") && d.press("Reveal in Finder") && asked.back() == "reveal " + d.path && !d.shows("Reveal in Finder"));
    CHECK(d.press("Send to"));
    d.stage.type("quick"), d.stage.key(key::enter);
    CHECK_EQ(asked.back(), "quicktime " + d.path);
    CHECK(d.press("Send to"));
    d.stage.key(key::up), d.stage.key(key::up), d.stage.key(key::enter);  // "Save As…"
    CHECK(d.waits_for([&] { return asked.back() == "choose " + d.path; }));  // The user cancels the panel.

    // The export of the second half, without the microphone.
    d.answer = d.dir / "out.mp4";
    CHECK(write_file(layers_path(d.answer), "{}"));
    d.click(1), d.type("i");
    CHECK(d.press("Export") && d.press("Resolution") && d.press("480 × 300") && d.press("Low") && d.press("Microphone") && d.press("Export"));
    CHECK(d.waits_for([&] { return d.stage.find("Resolution") == nullptr; }));
    const Movie m = read_movie(d.answer);
    CHECK(m.size == Pixels(480, 300) && near(m.seconds, 1, 0.01) && m.pictures.front().number == 30 && m.sounds.size() == 1 && m.sounds[0].loud(0, 1) == 0);
    CHECK(!file_exists(layers_path(d.answer)));  // The new movie contains its layers.

    // A cancel leaves nothing.
    d.answer = d.dir / "never.mp4";
    CHECK(d.press("Export") && d.press("Export") && d.waits_for([&] { return d.stage.find("Resolution") && !d.stage.find("Resolution")->enabled; }));
    CHECK(d.press("Cancel") && !d.shows("Resolution"));
    run_until([] { return false; }, 0.3);
    const auto files = list_folder(folder);
    CHECK(std::ranges::none_of(files, [](const auto & f) { return f.name.contains("never") || f.name.contains("export"); }));

    // The export replaces the recording. Then the editor shows the new one.
    d.answer = d.path;
    CHECK(d.press("Export") && d.press("Export") && d.waits_for([&] { return d.stage.find("Resolution") == nullptr; }));
    CHECK(d.shows("Größe 1.mp4") && !d.shows("Reset") && near(read_movie(d.path).seconds, 1, 0.01) && !file_exists(layers_path(d.path)));
    CHECK(d.waits_for([&] { return d.stage.find("Timeline")->enabled; }));
    d.stage.click({ Desk::x(2), Desk::kLane }), d.at(1);  // With one sound, the ruler is lower.

    // Only a movie opens.
    CHECK(!d.editor.open(d.dir / "none.mp4") && !d.editor.open(folder) && write_file(d.dir / "a.txt", "x") && !d.editor.open(d.dir / "a.txt"));
    CHECK(::symlink(d.path.c_str(), (d.dir / "link.mp4").c_str()) == 0 && !d.editor.open(d.dir / "link.mp4") && d.shows("Größe 1.mp4"));
    CHECK(d.editor.open(d.dir / "taken.mp4") && d.shows("taken.mp4") && d.press("Play") && d.shows("Play"));
}

TEST("the player of macOS") {
    const TempFolder dir;
    make_still_movie(dir / "demo.mp4");  // Without sound.
    const auto clip = open_clip(dir / "demo.mp4");
    if (!clip) return;
    const auto          player = make_player(*clip);
    std::vector<double> times;
    bool                ended = false;
    player->moved = [&](double t) { times.push_back(t); }, player->ended = [&] { ended = true; };
    player->seek(0.3, false), player->seek(1, false), player->seek(2.4, true);  // Only the last one counts.
    player->set_volumes(clip->info.unchanged());
    CHECK(run_until([&] { return !times.empty() && near(times.back(), 2.4, 0.01); }));
    player->play(2);
    CHECK(run_until([&] { return ended; }) && times.size() > 30 && std::ranges::is_sorted(times.begin(), times.end() - 1) && near(times.back(), 3, 0.01));

    // The picture in a window. This window is not on the screen.
    ui::Window window({ .size = { 400, 300 }, .frameless = true, .clear = true }, [](ui::Ui &) {});
    player->attach(window, [](ui::Canvas & c) { c.fill({ 100, 50, 20, 20 }, ui::rgb(0xff0000)); });
    player->place({ 90, 40, 200, 125 }, 12, true);
    NSView * const picture = window.content().subviews.firstObject, * const over = picture.subviews.firstObject;
    CHECK(NSEqualRects(picture.frame, NSMakeRect(90, 40, 200, 125)) && NSEqualRects(over.frame, picture.bounds) && ![picture hitTest:NSMakePoint(100, 50)]);
    NSBitmapImageRep * const image = [over bitmapImageRepForCachingDisplayInRect:over.bounds];
    [over cacheDisplayInRect:over.bounds toBitmapImageRep:image];
    const auto alpha = [&](double x, double y) { return [image colorAtX:static_cast<NSInteger>(x / 200 * static_cast<double>(image.pixelsWide)) y:static_cast<NSInteger>(y / 125 * static_cast<double>(image.pixelsHigh))].alphaComponent; };
    CHECK(alpha(20, 20) == 1 && alpha(5, 20) == 0 && alpha(20, 5) == 0 && alpha(35, 20) == 0);
}

// --- The controls -----------------------------------------------------------------------------------------------

TEST("the controls of a recording") {
    RecordingControls         controls{ .no_system_audio = true };
    RecordingHud              hud(controls, false);
    std::chrono::milliseconds elapsed{ 83'400 };
    int                       changes = 0, stops = 0, discards = 0;
    hud.elapsed = [&] { return elapsed; };
    const auto a = hud.changed.connect([&] { ++changes; }), b = hud.stop.connect([&] { ++stops; }), c = hud.discard.connect([&] { ++discards; });
    ui::Stage stage([&](ui::Ui & ui) { hud.draw(ui); }, RecordingHud::kWindow, ui::make_theme(true, false));
    CHECK(!stage.find("Stop Recording"));
    hud.show(RecordingHud::Show::live);
    stage.advance(0.01);

    CHECK(stage.press("Microphone") && !controls.options.microphone && changes == 1);
    CHECK(stage.press("Microphone") && controls.options.microphone && changes == 2);
    CHECK(!stage.press("System Audio") || (!controls.options.system_audio && changes == 2));  // The recording has no such track.
    CHECK(stage.press("Camera") && controls.camera && stage.press("Draw") && controls.drawing && changes == 4);
    CHECK(stage.press("Stop Recording") && stops == 1);

    // A wrong click on the trash does not delete the recording.
    CHECK(!stage.find("Discard") && stage.press("Discard Recording") && discards == 0);
    CHECK(stage.find("Discard") && !stage.find("Microphone"));
    CHECK(stage.press("Keep Recording") && !stage.find("Discard") && stage.find("Microphone") && discards == 0);
    CHECK(stage.press("Discard Recording"));
    stage.advance(3.5);
    CHECK(stage.find("Discard"));
    stage.advance(1);
    CHECK(!stage.find("Discard"));
    CHECK(stage.press("Discard Recording") && stage.press("Discard") && discards == 1);

    // A drag on a button moves the bar, and does not press the button.
    using Kind = ui::Event::Kind;
    const ui::Point at{ RecordingHud::kBar.x + 20, RecordingHud::kBar.y + 20 };
    stage.send({ .kind = Kind::down, .at = at });
    stage.send({ .kind = Kind::move, .at = { at.x + 9, at.y } });
    stage.send({ .kind = Kind::up, .at = { at.x + 9, at.y } });
    CHECK_EQ(stops, 1);

    hud.show(RecordingHud::Show::processing);
    stage.advance(0.1);
    CHECK(!stage.find("Stop Recording"));
    hud.show(RecordingHud::Show::nothing);
    stage.advance(0.01);
    CHECK(std::ranges::all_of(stage.pixels(), [](uint32_t p) { return p == 0; }));
}

TEST("the shape and the place of the camera") {
    CHECK(camera_shape(CameraFrame::circle).size == ui::Size(180, 180) && camera_shape(CameraFrame::circle).radius == 90);
    CHECK(camera_shape(CameraFrame::square, 1000).size == ui::Size(600, 600) && camera_shape(CameraFrame::square, 1).size == ui::Size(64, 64));
    CHECK(camera_shape(CameraFrame::portrait).size == ui::Size(140, 202) && camera_shape(CameraFrame::portrait).radius == 24);

    // A program without the text for the question of macOS never touches the camera.
    CameraPicture picture;
    CHECK(!CameraPicture::available() && !picture.show(CameraFrame::circle) && !picture.visible() && cameras().empty());

    const ui::Rect screen{ 0, 25, 1000, 700 }, bar{ 10, 10, 80, 20 };
    CHECK(dragged_frame(bar, { 100, 50 }, { 5, 5 }, { 505, 305 }, screen) == ui::Rect(500, 300, 100, 50));
    CHECK(dragged_frame(bar, { 100, 50 }, { 5, 5 }, { -500, -500 }, screen, 4) == ui::Rect(-6, 19, 100, 50));
    CHECK(dragged_frame(bar, { 100, 50 }, { 5, 5 }, { 5000, 5000 }, screen, 4) == ui::Rect(906, 691, 100, 50));
}

TEST("a voice moves the bars") {
    const auto height = [](ui::VoiceMeter & meter) {
        ui::Stage  stage([&](ui::Ui & ui) { meter.draw(ui.canvas(), ui.bounds(), { .still = true }); }, { 32, 22 }, ui::make_theme(true, false), 1);
        const auto pixels = stage.pixels();
        return std::ranges::count_if(pixels, [](uint32_t p) { return p >> 24 > 128; });
    };
    ui::VoiceMeter meter;
    CHECK(!meter.step(0.1));
    const auto silent = height(meter);
    for (int i = 0; i < 20; ++i) meter.feed(0.1f), CHECK(meter.step(0.02));
    CHECK(height(meter) > 3 * silent);
    int steps = 0;
    while (meter.step(0.1) && steps < 100) ++steps;
    CHECK(steps < 30 && height(meter) == silent);  // It comes to rest, and does not need more pictures.
}

TEST("the question before a recording") {
    using Kind = ui::Event::Kind;
    CHECK(dragged_area({ 10, 10, 100, 100 }, 0, 0, { 500, -50 }, { 300, 200 }) == ui::Rect(200, 0, 100, 100));
    CHECK(dragged_area({ 10, 10, 100, 100 }, -1, 0, { 90, 7 }, { 300, 200 }) == ui::Rect(78, 10, 32, 100));
    CHECK(dragged_area({ 10, 10, 100, 100 }, 1, 1, { 900, 20.4f }, { 300, 200 }) == ui::Rect(10, 10, 290, 120));
    CHECK(dragged_area({ 10, 10, 100, 100 }, 0, -1, { 0, -90 }, { 300, 200 }) == ui::Rect(10, 0, 100, 110));

    RecordingControls                             controls;
    RecordingSetup                                setup(controls, false);
    int                                           answers = 0, picks = 0, changes = 0;
    std::optional<RecordingTarget>                target;
    setup.done          = [&](auto t) { ++answers, target = t; };
    setup.choose_window = [&] { ++picks; };
    setup.microphones   = { { "m1", "Studio" } };
    const auto changed  = setup.changed.connect([&] { ++changes; });
    const auto screen   = ui::screens().front();
    const auto open     = [&] {
        setup.open(screen.id);
        return std::make_unique<ui::Stage>([&](ui::Ui & ui) { setup.draw(ui); }, ui::Size{ 1400, 900 }, ui::make_theme(true, false), 1);
    };
    const auto drag = [](ui::Stage & stage, ui::Point from, ui::Point to) {
        stage.send({ .kind = Kind::down, .at = from });
        stage.send({ .kind = Kind::move, .at = { (from.x + to.x) / 2, (from.y + to.y) / 2 } });
        stage.send({ .kind = Kind::move, .at = to });
        stage.send({ .kind = Kind::up, .at = to });
    };
    const auto answer = [&](int n) { return run_until([&] { return answers == n; }); };

    // An area: draw it, move it, make it larger, and record it.
    auto stage = open();
    CHECK(!stage->find("Record Area"));
    drag(*stage, { 100, 100 }, { 110, 110 });  // Too small.
    CHECK(!stage->find("Record Area"));
    drag(*stage, { 300, 250 }, { 100, 100.4f });
    CHECK(stage->find("Record Area"));
    drag(*stage, { 200, 150 }, { 220, 160 });
    drag(*stage, { 320, 260 }, { 400, 300 });
    CHECK(stage->press("Mic") && !controls.options.microphone && stage->press("Audio") && controls.options.system_audio && stage->press("Clicks") && controls.options.clicks);
    CHECK(stage->press("Record Area") && answer(1));
    CHECK(target && target->display == screen.id && target->area.moved(-screen.frame.x, -screen.frame.y) == ui::Rect(120, 110, 280, 190));

    // The menus.
    stage = open();
    stage->key(key::space);  // The full screen.
    CHECK(stage->press("Mic Options") && stage->press("Studio") && controls.options.microphone && controls.options.microphone_uid == "m1" && !stage->find("Studio"));
    CHECK(stage->press("Mic Options") && stage->press("None") && !controls.options.microphone);
    CHECK(stage->press("Options") && stage->press("Record at 2×") && controls.options.scale_1x);
    const std::tuple<std::string_view, std::string_view> choices[] = { { "Maximum size", "720p" }, { "Frame rate", "30 fps" }, { "Video codec", "HEVC" }, { "Quality", "Max" }, { "Camera frame", "Portrait" } };
    for (const auto & [page, choice] : choices) CHECK(stage->press(page) && stage->press(choice) && stage->find("Restore Defaults"));
    CHECK(controls.options.max_height == 720 && controls.options.frame_rate == 30 && controls.options.codec == VideoCodec::hevc && controls.options.quality > 1.5 && controls.frame == CameraFrame::portrait);
    CHECK(stage->press("Restore Defaults") && controls.options.max_height == 0 && controls.options.frame_rate == 60 && controls.options.codec == VideoCodec::h264 && controls.options.quality == 1 && !controls.options.scale_1x &&
          controls.frame == CameraFrame::circle && !controls.options.clicks);
    CHECK_EQ(changes, 12);

    // Escape closes the page, the menu, and then the setup.
    CHECK(stage->press("Quality") && stage->find("Standard"));
    stage->key(key::escape);
    CHECK(!stage->find("Standard") && stage->find("Quality"));
    stage->key(key::escape);
    CHECK(!stage->find("Quality") && stage->find("Options") && answers == 1);
    stage->key(key::enter);
    CHECK(answer(2) && target && target->area.empty());
    stage->key(key::escape);
    CHECK(answer(3) && !target);

    stage = open();
    stage->key(key::enter);  // There is no area yet.
    stage->key(key::space);
    CHECK(stage->press("Window") && stage->press("Record Window") && run_until([&] { return picks == 1; }) && answers == 3);
    CHECK(RecordingSetup::card_frame({ 700, 500 }) == ui::Rect(201, 266, 298, 184) && RecordingSetup::card_frame({ 1000, 600 }) == ui::Rect(652, 208, 298, 184));
}

TEST("a recording from the start to the file") {
    const TempFolder dir;
    SettingsStore    settings(dir / "settings.json");
    CHECK(settings.update([](Settings & s) { s.capture_max_resolution = 100, s.capture_frame_rate = 24, s.mic_uid = "m2", s.capture_record_copy_file = false; }));
    const auto                 wire = std::make_shared<FakeStream::Wire>();
    std::vector<RecordedMovie> saved;
    std::string                error;
    std::vector<bool>          kept;
    int                        drawings = 0;
    Fn<void()>                 closed;
    RecordingSession           session(settings,
                                       { .new_file      = [&](bool keep) -> Result<std::string> { return kept.push_back(keep), dir / "movie.mp4"; },
                                         .open_drawing  = [&](const RecordingTarget & t, Fn<void()> f) { return closed = std::move(f), drawings += t.display == 7 ? 1 : 100, true; },
                                         .close_drawing = [&] { --drawings; } },
                                       FakeStream::system(wire), false);
    const auto a = session.saved.connect([&](const RecordedMovie & m) { saved.push_back(m); }), b = session.failed.connect([&](const std::string & why) { error = why; });
    const RecordingControls & controls = session.prepare();
    using enum RecordingSession::State;
    ui::Stage  hud([&](ui::Ui & ui) { session.hud().draw(ui); }, RecordingHud::kWindow, ui::make_theme(true, false), 1);
    const auto reaches = [&](RecordingSession::State state) { return run_until([&] { return session.state() == state; }) && (hud.advance(0.01), true); };

    CHECK(!session.stop() && !session.pause() && !session.resume() && !session.cancel());
    CHECK(session.start({ .display = 7 }, true, false) && !session.start({}, true, false));
    hud.advance(0.01);
    CHECK(hud.press("Microphone") && hud.press("Microphone") && hud.press("Microphone"));  // Before the movie exists.
    CHECK(reaches(recording) && !controls.options.microphone && controls.no_system_audio);
    CHECK(wire->options.microphone && !wire->options.system_audio && wire->options.microphone_uid == "m2" && wire->options.frame_rate == 24 && wire->size == Pixels(160, 100));
    for (int i = 0; i < 10; ++i) FakeStream::send_frame(*wire, i), wire->sample(Track::microphone, tone(0.5f, host_now()).get()), run_until([] { return false; }, 0.02);
    CHECK_EQ(wire->looks, 1);
    CHECK(hud.press("Draw") && drawings == 1 && wire->looks == 2 && hud.press("Draw") && drawings == 0 && wire->looks == 2 && hud.press("Draw") && drawings == 1 && wire->looks == 3);
    closed(), drawings = 0;
    CHECK(!controls.drawing && hud.press("Draw") && drawings == 1);
    CHECK(session.pause() && session.state() == paused && session.resume());
    CHECK(hud.press("Stop Recording") && reaches(idle) && drawings == 0 && !controls.drawing);
    if (CHECK(saved.size() == 1u && error.empty() && kept == std::vector{ true })) {
        const Movie movie = read_movie(saved[0].path);
        CHECK(saved[0].path == dir / "movie.mp4" && movie.seconds > 0.15 && movie.seconds < 2 && !movie.pictures.empty());
        CHECK(movie.sounds.empty() || movie.sounds[0].loud(0, 1) < 0.01f);  // The user muted the microphone.
    }

    // The user discards a recording, or does not keep it.
    CHECK(remove_file(dir / "movie.mp4") && settings.update([](Settings & s) { s.capture_record_save_file = false; }));
    CHECK(session.start({}, false, true) && reaches(recording));
    CHECK(hud.press("Discard Recording") && hud.press("Discard") && session.state() == idle && saved.size() == 1 && error.empty() && kept == std::vector({ true, false }));
    CHECK(settings.update([](Settings & s) { s.capture_quick_access = false; }) && !session.start({}, true, false));
    CHECK_EQ(error, "Enable Save, Copy, or Quick Access to record screen.");
    CHECK(settings.update([](Settings & s) { s.capture_quick_access = true; }));
    wire->source = fail("No display");
    CHECK(session.start({}, true, false) && reaches(idle) && error == "No display" && !file_exists(dir / "movie.mp4"));
}

}  // namespace cex
