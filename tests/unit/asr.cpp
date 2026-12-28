#include "asr/chunks.hpp"
#include "audio/file.hpp"
#include "audio/pauses.hpp"
#include "base/text.hpp"
#include "check.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <map>
#include <mutex>
#include <thread>

namespace cex {
namespace {

// Speech for the test engine: a word is a tone of 240 ms, and its volume is the letter. "ab c" has a pause of one second.
std::vector<float> say(std::string_view words) {
    std::vector<float> out;
    const auto         noise = [&](int ms, float volume) { for (size_t i = ms_to_samples(ms); i-- > 0;) out.push_back(uniform(-volume, volume)); };
    for (const char c : words) {
        if (c == ' ') {
            noise(1000, 0.0004f);
            continue;
        }
        for (size_t i = 0; i < ms_to_samples(240); ++i) out.push_back(static_cast<float>(c - 'a' + 1) * 0.03f * std::sin(static_cast<float>(i) * 0.2f));
        noise(100, 0.001f);
    }
    return out;
}
Pcm pcm(std::string_view words) { return std::make_shared<const std::vector<float>>(say(words)); }

std::string hear(std::span<const float> audio) {
    std::string out;
    float       peak = 0;
    for (size_t at = 0; at + 320 <= audio.size(); at += 320) {
        const auto level = level_of(audio.subspan(at, 320));
        if (level.rms > 0.01f) peak = std::max(peak, level.peak);
        else if (peak > 0) out += static_cast<char>('a' + std::lround(std::exchange(peak, 0) / 0.03f) - 1);
    }
    if (peak > 0) out += static_cast<char>('a' + std::lround(peak / 0.03f) - 1);
    return out;
}

// An engine without a model. The path of a model says how it works.
struct Fake {
    std::mutex                               lock;
    std::vector<std::pair<std::string, size_t>> runs;  // Model and samples.
    std::vector<SpeechOptions>               options;
    std::map<std::string, std::string>       answers;  // Replaces what the engine hears. "error" is an error.
    std::atomic<int>                         models = 0, slow_ms = 0, warm_ups = 0, fails = 0;  // `fails`: the next runs with an error.
    std::atomic<bool>                        busy   = false;

    void clear() {
        const std::lock_guard g(lock);
        runs.clear(), options.clear(), answers.clear(), slow_ms = 0, warm_ups = 0;
    }
    size_t count() {
        const std::lock_guard g(lock);
        return runs.size();
    }
} fake;

struct FakeModel final : Recognizer {
    explicit FakeModel(const std::string & path) : path_(path) {
        ++fake.models;
        info_ = { .architecture = "parakeet", .gpu = true, .streams = path.contains("live") };
    }
    ~FakeModel() override { --fake.models; }
    const SpeechInfo & info() const override { return info_; }
    Result<Transcript> run(std::span<const float> audio, const SpeechOptions & options, std::stop_token stop) override {
        if (std::ranges::all_of(audio, [](float x) { return x == 0; })) return ++fake.warm_ups, Transcript{};
        fake.busy = true;
        for (int i = fake.slow_ms; i > 0 && !stop.stop_requested(); --i) std::this_thread::sleep_for(1ms);
        fake.busy = false;
        if (stop.stop_requested()) return std::unexpected(kCancelled);
        if (fake.fails > 0) return --fake.fails, fail("the GPU is gone");
        const std::lock_guard g(fake.lock);
        fake.runs.emplace_back(path_, audio.size());
        fake.options.push_back(options);
        const auto text = hear(audio);
        const auto it   = fake.answers.find(text);
        if (it != fake.answers.end() && it->second == "error") return fail("the GPU is gone");
        return Transcript{ .text = it == fake.answers.end() ? text : it->second, .words = { { 100, 200, text } }, .run_ms = 1 };
    }
    Result<> begin(const SpeechOptions &) override {
        if (!info_.streams) return fail("no live text");
        live_.emplace();
        return {};
    }
    Result<std::optional<std::string>> feed(std::span<const float> audio, std::stop_token) override {
        live_->append_range(audio);
        return "~" + hear(*live_);
    }
    Result<Transcript> finish(std::stop_token) override { return Transcript{ .text = "final " + hear(*live_) }; }
    void               reset() override { live_.reset(); }

    std::string                       path_;
    SpeechInfo                        info_;
    std::optional<std::vector<float>> live_;
};

Result<const EngineLibrary *> library() {
    static constexpr EngineLibrary kLibrary{ .open = [](const LoadOptions & o) -> Result<std::unique_ptr<Recognizer>> {
                                                std::this_thread::sleep_for(5ms);
                                                if (o.path.contains("bad")) return fail("a bad file");
                                                return std::make_unique<FakeModel>(o.path);
                                            },
                                             .transcribe_file = nullptr };
    return &kLibrary;
}
bool ready(const Speech & s, std::string_view path) {
    return run_until([&] { return s.state() == Speech::State::ready && s.model().path == path; });
}
template <class T> T wait(Task<T> task) {
    std::optional<T> out;
    start([](Task<T> t, std::optional<T> & to) -> Task<> { to = co_await std::move(t); }(std::move(task), out));
    CHECK(run_until([&] { return out.has_value(); }));
    return std::move(*out);
}
std::string text(const Result<Transcript> & t) { return t ? t->text : "error: " + t.error().message; }

}  // namespace

TEST("speech loads models and transcribes") {
    fake.clear();
    Speech s(library);
    CHECK_EQ(text(wait(s.transcribe(pcm("a")))), "error: No speech model installed");
    s.load({ .path = "one" });
    CHECK(s.state() == Speech::State::loading);
    CHECK_EQ(text(wait(s.transcribe(pcm("ab")))), "ab");  // The job waits for the model.
    CHECK(ready(s, "one") && s.info().architecture == "parakeet" && fake.runs.back().second == 30'400);  // A short clip gets silence.
    CHECK_EQ(text(wait(s.transcribe(pcm("ab cd")))), "abcd");
    CHECK_EQ(fake.runs.back().second, say("ab cd").size() + 6'400);

    s.load({ .path = "bad" });  // The old model stays.
    CHECK(run_until([&] { return s.state() != Speech::State::loading; }));
    CHECK(s.state() == Speech::State::ready && s.model().path == "one" && s.error() == "a bad file");
    s.load({ .path = "two" });
    s.load({ .path = "three" });  // Nobody waits for "two" now.
    CHECK_EQ(text(wait(s.transcribe(pcm("a")))), "a");
    CHECK(fake.runs.back().first == "one" && ready(s, "three"));
    CHECK_EQ(text(wait(s.transcribe(pcm("a")))), "a");
    CHECK(fake.runs.back().first == "three" && fake.models == 1);

    s.unload();
    CHECK_EQ(text(wait(s.transcribe(pcm("a")))), "error: No speech model installed");
    CHECK(fake.models == 0 && s.state() == Speech::State::empty);
    s.load({ .path = "bad" });
    CHECK_EQ(text(wait(s.transcribe(pcm("a")))), "error: a bad file");
    CHECK(run_until([&] { return s.state() == Speech::State::failed; }));
}
TEST("a dictation keeps its model") {
    fake.clear();
    Speech s(library);
    s.load({ .path = "one" });
    auto hold = s.hold();
    CHECK(ready(s, "one"));
    s.load({ .path = "two" });
    CHECK(!run_until([&] { return s.model().path == "two"; }, 0.05) && s.state() == Speech::State::loading);
    CHECK_EQ(text(wait(s.transcribe(pcm("a")))), "a");
    CHECK_EQ(fake.runs.back().first, "one");
    hold.reset();
    CHECK(ready(s, "two"));
}
TEST("speech stops on request") {
    fake.clear();
    std::stop_source stop;
    {
        Speech s(library);
        s.load({ .path = "one" });
        fake.slow_ms = 2000;
        std::string result;
        start([](Speech & x, std::stop_token t, std::string & to) -> Task<> { to = text(co_await x.transcribe(pcm("a"), {}, t)); }(s, stop.get_token(), result));
        CHECK(run_until([] { return fake.busy.load(); }));
        stop.request_stop();
        CHECK(run_until([&] { return result == "error: cancelled"; }, 1));
        CHECK_EQ(text(wait(s.transcribe(pcm("a"), {}, stop.get_token()))), "error: cancelled");
        CHECK(fake.count() == 0);
        fake.slow_ms = 0;
        s.load({ .path = "two" });  // The destructor waits for the load.
    }
    CHECK(run_until([] { return fake.models == 0; }));  // A model that came too late waits in the main loop.
}
TEST("live text") {
    fake.clear();
    Speech s(library);
    s.load({ .path = "live" });
    std::string shown, second;
    auto        stream = s.stream({}, [&](const std::string & t) { shown = t; });
    stream->feed(say("ab"));
    CHECK(run_until([&] { return shown == "~ab"; }));
    CHECK_EQ(text(wait(s.transcribe(pcm("xy")))), "xy");  // Other audio does not end the stream.
    stream->feed(say("c"));
    CHECK(run_until([&] { return shown == "~abc"; }));
    CHECK_EQ(text(wait(stream->finish())), "final abc");
    stream = s.stream({}, [&](const std::string & t) { shown = t; });
    stream->feed(say("d"));
    CHECK(run_until([&] { return shown == "~d"; }));
    auto other = s.stream({}, [&](const std::string & t) { second = t; });
    other->feed(say("e"));
    CHECK(run_until([&] { return second == "~e"; }));
    CHECK(!wait(stream->finish()));
    s.load({ .path = "live 2" });  // Another model ends the stream, but not the app.
    CHECK(ready(s, "live 2"));
    other->feed(say("f"));
    CHECK(!wait(other->finish()) && second == "~e");
}
TEST("the options for the engine") {
    const auto o = checked({ .language = "auto", .vocabulary = { { " Codex ", { "co dex", "x", " " } }, { "codex", { "code ex" }, true }, { "", {} }, { "\xff", {} }, { std::string("a\0b", 3), {} } } });
    CHECK(o.language.empty() && o.vocabulary.size() == 1);
    CHECK(o.vocabulary[0].text == "Codex" && o.vocabulary[0].from_screen && o.vocabulary[0].sounds_like == std::vector<std::string>{ "co dex", "code ex" });
    CHECK_EQ(checked({ .language = "en" }).language, "en");
    CHECK_EQ(checked({ .language = "abcdefghijklmn\u00e9" }).language, "abcdefghijklmn");
    SpeechOptions many;
    for (int i = 0; i < 700; ++i) many.vocabulary.push_back({ std::format("word{}", i), { "aa", "bb", "cc" } });
    many = checked(std::move(many));
    size_t sounds = 0;
    for (const auto & t : many.vocabulary) sounds += t.sounds_like.size();
    CHECK(many.vocabulary.size() == 512 && sounds == 1024);
}

TEST("a short dictation") {
    fake.clear();
    Speech s(library);
    s.load({ .path = "one" });
    CHECK(ready(s, "one"));
    {
        TakeTranscriber take(s, {});
        for (const auto audio = say("abc"); const auto part : split_audio(audio, 0)) take.feed(part);
        CHECK_EQ(text(wait(take.finish())), "abc");
        CHECK(fake.count() == 1 && take.audio().size() == say("abc").size());
    }
    {
        TakeTranscriber take(s, {});  // Nobody spoke.
        take.feed(std::vector<float>(16'000));
        const auto t = wait(take.finish());
        CHECK(t && t->text.empty() && t->audio_ms == 1000 && fake.count() == 1);
    }
    {
        TakeTranscriber take(s, {});  // The words are ready before the end, because only silence follows.
        take.feed(say("ab"));
        take.prepare();
        CHECK(run_until([] { return fake.count() == 2; }));
        take.feed(std::vector<float>(3'200));
        CHECK_EQ(text(wait(take.finish())), "ab");
        CHECK(fake.count() == 2);
    }
    {
        TakeTranscriber take(s, {});
        take.feed(say("ab"));
        take.prepare();
        take.feed(say("c"));  // One more word.
        CHECK_EQ(text(wait(take.finish())), "abc");
    }
    {
        TakeTranscriber take(s, {});  // A pause also starts the work.
        const size_t    before = fake.count();
        const auto audio = say("ab ");
        for (size_t at = 0; at < audio.size(); at += 320) take.feed(std::span(audio).subspan(at, 320));
        CHECK(run_until([&] { return fake.count() == before + 1; }));
        CHECK_EQ(text(wait(take.finish())), "ab");
        CHECK(fake.count() == before + 1);
    }
    CHECK(s.state() == Speech::State::ready && fake.warm_ups == 5);  // Each dictation makes the model ready one time.
}
TEST("the text before the end of a dictation") {
    fake.clear();
    Speech s(library);
    s.load({ .path = "one" });
    CHECK(ready(s, "one"));
    std::vector<std::string> early;
    const auto               told = [&](size_t count, std::string_view text) { return run_until([&] { return early.size() == count; }) && early.back() == text; };
    TakeTranscriber          take(s, { .early = [&](const std::string & t) { early.push_back(t); } });
    const std::string        first(38, 'a');
    take.feed(say(first + " "));
    CHECK(told(1, first));  // A complete piece, and only silence after it.
    take.feed(say("b"));
    (void) run_until([] { return false; }, 0.05);
    CHECK(early.size() == 1);  // Nobody asked for the text of "b".
    take.prepare();
    CHECK(told(2, first + " b"));
    take.feed(std::vector<float>(1'600));
    take.prepare();
    CHECK(early.size() == 3 && early.back() == early[1]);  // At once, because nothing is new.
    fake.slow_ms = 30;
    take.feed(say("c"));
    take.prepare();
    take.feed(say("d"));  // The user still speaks, so the text of "bc" is not complete.
    (void) run_until([] { return false; }, 0.08);
    CHECK(early.size() == 3);
    take.prepare();
    CHECK(told(4, first + " bcd"));
    take.feed(say("e"));
    take.prepare();
    CHECK_EQ(text(wait(take.finish())), first + " bcde");
    (void) run_until([] { return false; }, 0.02);
    CHECK(early.size() == 4);  // Not after `finish`.
}
TEST("a long dictation is transcribed while it runs") {
    fake.clear();
    Speech s(library);
    s.load({ .path = "live" });
    CHECK(ready(s, "live"));
    std::string     shown;
    TakeTranscriber take(s, { .speech = { .word_times = true }, .live = [&](const std::string & t) { shown = t; } });
    // 40 words take 13.6 seconds.
    const std::string first = std::string(20, 'a') + std::string(20, 'b'), second = std::string(40, 'c');
    const auto        play  = [&](std::string_view words) {
        const auto audio = say(words);
        for (size_t at = 0; at < audio.size(); at += 1600) take.feed(std::span(audio).subspan(at, std::min<size_t>(1600, audio.size() - at)));
    };
    play(first + " ");
    CHECK(run_until([&] { return shown.starts_with(first); }));  // The result replaced the live words.
    play(second + " ");
    play("def");
    CHECK(run_until([&] { return shown == first + " " + second + " ~def"; }));
    size_t longest = 0;
    {
        const std::lock_guard g(fake.lock);
        for (const auto & [_, n] : fake.runs) longest = std::max(longest, n);
        fake.runs.clear();
    }
    const auto t = wait(take.finish());
    CHECK_EQ(text(t), first + " " + second + " def");
    CHECK(fake.count() == 1 && fake.runs[0].second < 40'000 && longest < 16'000 * 16);  // Only the rest.
    CHECK(t->words.size() == 3 && t->words[1].start_ms > 13'000 && t->words[1].start_ms < 15'000 && t->run_ms == 3);
}
TEST("a long dictation without a pause") {
    fake.clear();
    Speech s(library);
    s.load({ .path = "one" });
    CHECK(ready(s, "one"));
    TakeTranscriber take(s, {});
    auto            audio = say(std::string(340, 'h'));  // 115 seconds, in a loud room.
    for (float & x : audio) x += uniform(-0.01f, 0.01f);
    for (size_t at = 0; at < audio.size(); at += 320) take.feed(std::span(audio).subspan(at, std::min<size_t>(320, audio.size() - at)));
    CHECK(run_until([] { return fake.count() == 2; }));  // A piece is not longer than the model can take.
    CHECK(fake.runs[0].second <= 45 * 16'000 + 6'400 && fake.runs[0].second > 39 * 16'000);
    CHECK_EQ(std::ranges::count(text(wait(take.finish())), 'h'), 340);
    CHECK(fake.count() == 3);
}
TEST("pieces, questions, and phrases that nobody said") {
    fake.clear();
    Speech s(library);
    s.load({ .path = "one" });
    CHECK(ready(s, "one"));
    const std::string first(38, 'a'), all = first + "b";
    fake.answers = { { first, "Is it?" }, { "b", "good." }, { all, "Is it good?" }, { first + "c", "error" }, { "", "Thank you." } };
    {
        TakeTranscriber take(s, {});  // The model asked before it heard the end, so it hears all again.
        take.feed(say(first + " "));
        take.feed(say("b"));
        CHECK_EQ(text(wait(take.finish())), "Is it good?");
        CHECK(fake.runs.back().second > 13 * 16'000);
    }
    {
        TakeTranscriber take(s, {});
        take.feed(say(first + " "));
        take.feed(say("c"));
        CHECK_EQ(text(wait(take.finish())), "Is it? c");  // The second look at all of it fails, but the pieces have a text.
    }
    {
        TakeTranscriber take(s, {});
        take.feed(say("b" + std::string(38, 'c') + " "));  // The rest is silence.
        CHECK_EQ(text(wait(take.finish())), "b" + std::string(38, 'c'));
    }
    CHECK_EQ(text(wait(transcribe_long(s, pcm("b")))), "good.");
    double part = 0;
    CHECK_EQ(text(wait(transcribe_long(s, pcm(std::string(120, 'c') + " " + std::string(100, 'd')), {}, {}, [&](double p) { part = p; }))), std::string(120, 'c') + " " + std::string(100, 'd'));
    CHECK(part == 1);
    CHECK(wait(transcribe_long(s, pcm("")))->text.empty());
    CHECK_EQ(join_pieces(std::vector<std::string>{ " One", "", ", two", "\n", "three ", ". Four" }), "One, two three. Four");
    CHECK_EQ(join_pieces(std::vector<std::string>{ "今日は。　", "　\u00a0", "\u00a0いい\u3000天気\u2009" }), "今日は。 いい　天気");
    CHECK(is_silence_phrase(" Thank you. ") && is_silence_phrase("OK!") && is_silence_phrase("“Bye-bye”") == false && is_silence_phrase("Bye bye…") && !is_silence_phrase("Thank you, Anna") && !is_silence_phrase(""));
    CHECK(ends_with_question("Really?\"") && ends_with_question("本当？」　") && !ends_with_question("Really.") && !ends_with_question(""));
}
TEST("a piece that fails") {
    fake.clear();
    Speech s(library);
    s.load({ .path = "live" });
    CHECK(ready(s, "live"));
    const std::string first(38, 'a');
    fake.fails = 1;
    CHECK_EQ(text(wait(transcribe_long(s, pcm("abc")))), "abc");  // Each piece has a second chance.
    fake.fails = 2;
    CHECK_EQ(text(wait(transcribe_long(s, pcm("abc")))), "error: the GPU is gone");
    std::string     live;
    TakeTranscriber take(s, { .live = [&](const std::string & t) { live = t; } });
    take.feed(say(first + " "));
    CHECK(run_until([&] { return live.starts_with(first); }));
    take.feed(say("bc"));
    CHECK(run_until([&] { return live == first + " ~bc"; }));
    fake.fails = 2;
    CHECK_EQ(text(wait(take.finish())), "error: the GPU is gone");
    CHECK_EQ(take.text(), first + " ~bc");  // The live words are better than nothing.
}
TEST("a second model for the live words") {
    fake.clear();
    Speech s(library), draft(library);
    s.load({ .path = "one" });
    draft.load({ .path = "live" });
    std::string shown;
    {
        TakeTranscriber take(s, { .live = [&](const std::string & t) { shown = t; }, .draft = &draft });
        take.feed(say("abc"));
        CHECK(run_until([&] { return shown == "~abc"; }));
        CHECK_EQ(text(wait(take.finish())), "abc");
        CHECK_EQ(fake.runs.back().first, "one");
    }
    {
        TakeTranscriber take(draft, { .stream_is_final = true });
        take.feed(say("abc"));
        const size_t before = fake.count();
        CHECK_EQ(text(wait(take.finish())), "final abc");
        CHECK_EQ(fake.count(), before);
    }
    {
        TakeTranscriber take(s, { .stream_is_final = true });  // This model cannot stream.
        take.feed(say("abc"));
        CHECK_EQ(text(wait(take.finish())), "abc");
    }
    fake.slow_ms = 1000;
    std::string result;
    {
        TakeTranscriber take(s, {});
        take.feed(say("abc"));
        start([](TakeTranscriber & t, std::string & to) -> Task<> { to = text(co_await t.finish()); }(take, result));
        CHECK(run_until([] { return fake.busy.load(); }));
    }
    CHECK(run_until([&] { return result == "error: cancelled"; }, 0.8));
}

TEST("the window of a model") {
    const auto seconds = [](std::string name, int64_t limit = 0) { return piece_window({ .architecture = std::move(name), .max_audio_ms = limit }) / 16'000; };
    CHECK(seconds("parakeet") == 45 && seconds("whisper") == 28 && seconds("sensevoice_small") == 28 && seconds("cohere") == 32 && seconds("qwen3_asr") == 45 && seconds("new") == 30);
    CHECK(seconds("whisper", 30'000) == 28 && seconds("parakeet", 20'000) == 19 && seconds("parakeet", 1'000) == 45);
}

}  // namespace cex
