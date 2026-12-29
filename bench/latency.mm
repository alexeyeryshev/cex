// Measures what the user feels: the time from the release of the key to ⌘V.
//
//     make build/test/latency && build/test/latency > bench/results/latency.json
//
// The dictation is the complete one of the app, with a real speech model and the clean-up model. Only the ends are fake: the
// microphone plays a file in real time, and the paste goes to an app that does not exist. So it needs no permission, and
// nothing makes a sound. $CEX_MODEL is the model, and $CEX_CORPUS is a folder from `bench/make_corpus.py`.
//
// One line for each case goes to the terminal: the length of the speech, how long before the release the last word ends (a
// negative number is after the release), and the medians. The JSON goes to the standard output.
#define CHECK_NO_MAIN
#include "paste_fakes.h"

#include "audio/devices.hpp"
#include "audio/file.hpp"
#include "base/json.hpp"
#include "base/paths.hpp"
#include "dictation/service.hpp"
#include "media/output.hpp"
#include "media/synth.hpp"

#include <mutex>
#include <pthread.h>
#include <thread>

namespace cex {

struct Times {  // The medians of a case.
    double speech_s = 0, before_ms = 0, tail_ms = 0, work_ms = 0, total_ms = 0;
};
template <> inline constexpr auto kFields<Times> = std::tuple{ Field{ "speech_s", &Times::speech_s }, Field{ "before_ms", &Times::before_ms }, Field{ "tail_ms", &Times::tail_ms },
                                                               Field{ "work_ms", &Times::work_ms }, Field{ "total_ms", &Times::total_ms } };

namespace {

constexpr int kRate = 48'000;

// A microphone that plays `sound`, 10 ms at a time. After it, the room is quiet.
class FakeMicrophone final : public InputHardware {
  public:
    struct Room {
        std::mutex            lock;
        std::shared_ptr<Tape> tape;
        std::vector<float>    sound;
        size_t                at = 0;
        void play(std::vector<float> s) {
            const std::lock_guard g(lock);
            sound = std::move(s), at = 0;
        }
    };
    explicit FakeMicrophone(std::shared_ptr<Room> room) : room_(std::move(room)), thread_([r = room_](const std::stop_token & stop) {
        ::pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
        std::vector<float> block(kRate / 100);
        for (auto next = Clock::now(); !stop.stop_requested(); std::this_thread::sleep_until(next)) {
            const std::lock_guard g(r->lock);
            for (float & x : block) x = r->at < r->sound.size() ? r->sound[r->at++] : uniform(-2e-4f, 2e-4f);
            if (r->tape) r->tape->write(block);
            next += 10ms;
        }
    }) {}
    Inputs       inputs() override { return { { { "built-in", "Microphone", false, true } }, "built-in" }; }
    Result<Open> open(const std::string &, Fn<void()> ready, Fn<void()>) override {
        const std::lock_guard g(room_->lock);
        room_->tape = std::make_shared<Tape>(kRate, std::move(ready));
        return Open{ room_->tape, room_ };
    }
    std::shared_ptr<void> watch(Fn<void()>) override { return room_; }

  private:
    std::shared_ptr<Room> room_;
    std::jthread          thread_;
};

struct NoOutput final : Output {
    std::string           device() override { return "speakers"; }
    std::shared_ptr<void> watch(Fn<void()>) override { return {}; }
    bool                  playing() override { return false; }
    std::optional<float>  volume(const std::string &) override { return 0.5f; }
    bool                  set_volume(const std::string &, float) override { return true; }
    std::optional<bool>   muted(const std::string &) override { return false; }
    bool                  set_muted(const std::string &, bool) override { return true; }
    bool                  muffle() override { return false; }
    void                  unmuffle(const Fn<bool()> &) override {}
    void                  forget_muffle() override {}
    std::shared_ptr<void> pause_players() override { return {}; }
};
struct NoSpeaker final : Speaker {
    void open() override {}
    void play(std::shared_ptr<const Clip>, float) override {}
    void close() override {}
};
// Remembers when ⌘V came.
struct Target final : PasteHost {
    FakeHost          app;
    Clock::time_point pasted{};
    void         prepare() override {}
    bool         press(KeyCode k, Mods held) override {
        if (k == key::v) pasted = Clock::now();
        return app.press(k, held);
    }
    bool         type(std::string_view text) override { return app.type(text); }
    bool         secure_input() override { return false; }
    AppInfo      front_app() override { return app.app; }
    Subscription on_front_app(Fn<void(const AppInfo &)> f) override { return app.on_front_app(std::move(f)); }
    bool         activate(const std::string & id) override { return app.activate(id); }
    void         keep_on_clipboard(std::string_view text) override { app.keep_on_clipboard(text); }
};

// The speech of a file at the rate of the microphone. The last word ends at the end of the result.
std::vector<float> speech_of(const std::string & path) {
    auto pcm = read_audio(path).value();
    while (!pcm.empty() && std::abs(pcm.back()) < 0.02f) pcm.pop_back();
    constexpr size_t   kTimes = kRate / kSampleRate;
    std::vector<float> out(pcm.size() * kTimes);
    for (size_t i = 0; i < out.size(); ++i) out[i] = std::lerp(pcm[i / kTimes], pcm[std::min(i / kTimes + 1, pcm.size() - 1)], static_cast<float>(i % kTimes) / kTimes);
    return out;
}
double median(std::vector<double> v) {
    std::ranges::nth_element(v, v.begin() + std::ssize(v) / 2);
    return v[v.size() / 2];
}
double milliseconds(Clock::duration d) { return std::chrono::duration<double, std::milli>(d).count(); }

struct Case {
    std::string clip;
    int         before, runs;  // The last word ends `before` ms before the release.
};

int measure() {
    const std::string model  = environment("CEX_MODEL", "/tmp/hexbench/home/rust/models/parakeet-unified-en-0.6b-Q8_0.gguf");
    const std::string corpus = environment("CEX_CORPUS", "/tmp/hexbench/corpus");
    const TempFolder  dir;
    PrivateClipboard  clipboard;
    clipboard::copy("the old clipboard");
    SettingsStore settings(dir / "settings.json");
    HistoryStore  history(dir / "history.cexlog", dir / "recordings");
    (void) settings.update([&](Settings & s) { s.model_path = model; });

    const auto            room    = std::make_shared<FakeMicrophone::Room>();
    const Speech::Library library = []() -> Result<const EngineLibrary *> { return &cex_engine_library; };
    Microphone            microphone(std::make_unique<FakeMicrophone>(room));
    Speech                speech(library);
    Cleanup               cleanup;
    Models                models(settings, { .own = std::string(folder_of(model)), .hex = dir / "none", .offers = {} });
    ModelKeeper           keeper(settings, models, speech, cleanup, library);
    Sounds                sounds(settings, std::make_unique<NoSpeaker>());
    OtherAudioGuard       other_audio(std::make_unique<NoOutput>(), "");
    Target                target;
    Paster                paster(target);
    Screen                screen([](auto, auto) { return std::make_unique<FakeElement>(); });
    Dictation             dictation({ settings, history, microphone, speech, cleanup, keeper, sounds, other_audio, target, paster, screen,
                                      [n = uint64_t{}] mutable { return n++; }, [] { return Access::granted; }, [] {}, [] { return false; } });
    keeper.start();
    if (!run_until([&] { return speech.state() == Speech::State::ready && microphone.open(); }, 30)) return std::println(stderr, "the model did not start: {}", speech.error()), 1;
    if (!run_until([&] { return cleanup.ready(); }, 10)) std::println(stderr, "without the clean-up model");

    Clock::time_point ended{};
    DictationResult   result;
    const auto        on_cue = dictation.cue.connect([&](Cue c) { c == Cue::stop ? void(ended = Clock::now()) : void(); });
    const auto        on_end = dictation.finished.connect([&](const DictationResult & r) { result = r; });
    std::vector<Times> all;
    for (const auto & [clip, before, runs] : { Case{ "clip-2.5s.wav", 200, 9 }, { "clip-2.5s.wav", 100, 9 }, { "clip-2.5s.wav", 0, 9 }, { "clip-2.5s.wav", -100, 9 }, { "clip-11.8s.wav", 200, 5 },
                                               { "clip-11.8s.wav", 100, 5 }, { "clip-11.8s.wav", 0, 5 }, { "clip-58.8s.wav", 100, 3 } }) {
        const auto          sound = speech_of(corpus + "/" + clip);
        const auto          held  = std::chrono::milliseconds(std::ssize(sound) * 1000 / kRate + before);
        std::vector<double> tail, work, total;
        for (int i = 0; i < runs; ++i) {
            (void) run_until([] { return false; }, 0.7);
            target.pasted = {};
            dictation.start(false, Clock::now());
            room->play(sound);
            const auto start = Clock::now();
            (void) run_until([&] { return Clock::now() - start >= held; }, 100);
            const auto released = Clock::now();
            dictation.stop(released);
            if (!run_until([&] { return !dictation.take().active(); }, 30) || target.pasted == Clock::time_point{}) return std::println(stderr, "no paste: {}", dictation.status().message), 1;
            tail.push_back(milliseconds(ended - released)), work.push_back(milliseconds(target.pasted - ended)), total.push_back(milliseconds(target.pasted - released));
            (void) paster.cancel();
        }
        all.push_back({ static_cast<double>(sound.size()) / kRate, static_cast<double>(before), median(tail), median(work), median(total) });
        const Times & t = all.back();
        std::println(stderr, "{:5.1f} s, last word {:4} ms before the release: tail {:6.1f} ms, then {:5.1f} ms, release to paste {:6.1f} ms ({} characters)", t.speech_s, before, t.tail_ms, t.work_ms, t.total_ms,
                     result.text.size());
    }
    std::println("{}", to_json(all));
    return 0;
}

}  // namespace
}  // namespace cex

int main() {
    const int code = cex::measure();
    std::fflush(stdout);
    ::_exit(code);  // Not the destructors of the engine.
}
