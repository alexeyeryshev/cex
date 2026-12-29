// Tests speech recognition with a real model and real audio:
//
//     make OUT=build/speech build/speech/test/speech && build/speech/test/speech ["part of a name"]
//
// $CEX_MODEL is the model, and $CEX_CORPUS is a folder from `bench/make_corpus.py`. The program also prints times.
#include "asr/chunks.hpp"
#include "audio/file.hpp"
#include "audio/pauses.hpp"
#include "base/paths.hpp"
#include "base/text.hpp"
#include "check.hpp"

#include <cmath>
#include <mach/mach.h>
#include <map>
#include <ranges>
#include <sys/clonefile.h>

namespace cex {
namespace {

const std::string kModel  = environment("CEX_MODEL", "/tmp/hexbench/home/rust/models/parakeet-unified-en-0.6b-Q8_0.gguf");
const std::string kCorpus = environment("CEX_CORPUS", "/tmp/hexbench/corpus");
const std::string kClips[] = { "clip-2.5s.wav", "clip-11.8s.wav", "clip-58.8s.wav" };

const std::vector<float> & audio(const std::string & name) {
    static std::map<std::string, std::vector<float>> all;
    if (!all.contains(name)) all[name] = read_audio(kCorpus + "/" + name).value_or(std::vector<float>());
    return all[name];
}
Pcm copy(std::span<const float> pcm) { return std::make_shared<std::vector<float>>(std::from_range, pcm); }

// Loads a model, and waits for it. All tests use the same `Speech`, because a load takes time.
void load(Speech & s, const LoadOptions & model) {
    const auto start = Clock::now();
    s.load(model);
    CHECK(run_until([&] { return s.state() != Speech::State::loading; }, 30) && s.model() == model && s.info().gpu == model.gpu);
    std::println("    the model is ready after {:.0f} ms", ms_since(start));
}
Speech & speech() {
    static std::optional<Speech> s;
    if (!s) {
        s.emplace([]() -> Result<const EngineLibrary *> { return &cex_engine_library; });
        load(*s, { .path = kModel });
        std::atexit([] { s.reset(); });  // Before the static objects of ggml end: they stop the program if a model lives.
    }
    return *s;
}

// Runs the main loop until the task ends.
template <class T> T wait(Task<T> task) {
    std::optional<T> out;
    start([](Task<T> t, std::optional<T> & to) -> Task<> { to = co_await std::move(t); }(std::move(task), out));
    CHECK(run_until([&] { return out.has_value(); }, 60));
    return std::move(*out);
}
std::string text_of(const Result<Transcript> & t) { return t ? t->text : "error: " + t.error().message; }
std::string offline(std::span<const float> pcm, SpeechOptions options = {}) { return text_of(wait(speech().transcribe(copy(pcm), std::move(options)))); }
// Lets the engine take the audio of a stream before the next block comes, as in a real recording.
void catch_up() { (void) wait(speech().transcribe(copy({}))); }

std::vector<std::string> words(std::string_view text) {
    std::string plain;
    for (const char c : lower(text)) plain += is_alnum(c) || c == '\'' ? c : ' ';
    return split_words(plain) | std::ranges::to<std::vector<std::string>>();
}
// The part of the words that is wrong.
double word_errors(std::string_view truth, std::string_view text) {
    const auto          a = words(truth), b = words(text);
    std::vector<size_t> row(std::from_range, std::views::iota(size_t{ 0 }, b.size() + 1));
    for (size_t i = 0; i < a.size(); ++i) {
        size_t before = std::exchange(row[0], i + 1);
        for (size_t j = 0; j < b.size(); ++j) before = std::exchange(row[j + 1], std::min({ row[j + 1] + 1, row[j] + 1, before + (a[i] != b[j]) }));
    }
    return static_cast<double>(row.back()) / static_cast<double>(std::max<size_t>(a.size(), 1));
}

double footprint_mb() {
    task_vm_info_data_t    info{};
    mach_msg_type_number_t n = TASK_VM_INFO_COUNT;
    ::task_info(mach_task_self(), TASK_VM_INFO, reinterpret_cast<task_info_t>(&info), &n);
    return static_cast<double>(info.phys_footprint) / 1e6;
}

// The texts of the clips without and with a vocabulary, and of a live stream.
std::vector<std::string> texts() {
    const SpeechOptions      vocabulary{ .language = "", .vocabulary = { { .text = "Kash-Key", .sounds_like = { "cache key" } }, { .text = "Stand-Up", .sounds_like = {} } } };
    std::vector<std::string> out;
    for (const auto & clip : kClips) out.push_back(offline(audio(clip))), out.push_back(offline(audio(clip), vocabulary));
    const auto & pcm    = audio(kClips[1]);
    const auto   stream = speech().stream({}, [](const std::string &) {});
    for (size_t at = 0; at < pcm.size(); at += 1600) stream->feed(std::span(pcm).subspan(at, std::min<size_t>(1600, pcm.size() - at))), catch_up();
    out.push_back(text_of(wait(stream->finish())));
    return out;
}

// Dictates audio in blocks of 100 ms. `ms` is the time from the last block to the text.
Transcript dictate(std::span<const float> pcm, double * ms = nullptr, TakeOptions options = {}) {
    TakeTranscriber take(speech(), std::move(options));
    for (size_t at = 0; at < pcm.size(); at += 1600) take.feed(pcm.subspan(at, std::min<size_t>(1600, pcm.size() - at))), catch_up();
    const auto start = Clock::now();
    take.prepare();
    auto t = wait(take.finish());
    if (ms) *ms = ms_since(start);
    CHECK(t);
    return t.value_or(Transcript());
}

// What this program prints with other variables of the environment.
std::vector<std::string> child(std::string_view environment) {
    const auto                                   command = std::format("CEX_PRINT_TEXTS=1 {} '{}/speech' 'prints the texts' 2>&1 | grep -v '^    '", environment, executable_dir());
    const std::unique_ptr<FILE, int (*)(FILE *)> pipe(::popen(command.c_str(), "r"), ::pclose);
    std::vector<std::string>                     lines;
    for (char line[8192]; std::fgets(line, sizeof line, pipe.get());) lines.emplace_back(trim(line));
    return lines;
}

}  // namespace

// Before the other tests: malloc keeps some freed memory after each load of a model.
TEST("the memory without a model") {
    (void) offline(audio(kClips[1]));
    const double busy = footprint_mb();
    (void) run_until([] { return false; }, 4);
    const double idle  = footprint_mb();
    const auto   start = Clock::now();  // The model is still in the memory of the GPU.
    (void) offline(audio(kClips[1]));
    std::println("    the first run after 4 s without work: {:.0f} ms", ms_since(start));
    speech().unload();
    (void) run_until([] { return false; }, 4);
    std::println("    {:.0f} MB during the work, {:.0f} MB some seconds later, {:.0f} MB without a model", busy, idle, footprint_mb());
    CHECK(footprint_mb() < 60);
    load(speech(), { .path = kModel });
}

// The next tests start the program again for this one.
TEST("prints the texts") {
    if (environment("CEX_PRINT_TEXTS").empty()) return;
    for (const auto & t : texts()) std::println("{}", t);
}
TEST("the texts are the same as from the engine without our mel, decoder, and start") {
    const auto stock = child("CEX_STOCK=1");
    const auto ours = texts();
    CHECK(ours.size() == 7 && stock.size() >= 7);  // The last line of the other program is its result.
    for (const auto & [a, b] : std::views::zip(ours, stock)) CHECK(words(a).size() > 5), CHECK_EQ(a, b);
    CHECK(std::ranges::any_of(ours, [](const auto & t) { return t.contains("Kash-Key"); }));
}
// The engine does the work itself if it cannot use our code, and then only the time is wrong.
TEST("the engine uses our mel and decoder") {
    const auto log = child("CEX_VERBOSE=1");
    CHECK(log.size() > 7);
    for (const auto & line : log) CHECK_EQ(line.contains("[cex] the engine uses its own") ? line : "", "");
}

TEST("a dictation is ready soon after its end") {
    for (const auto & clip : kClips) {
        double     ms   = 0;
        const auto text = offline(audio(clip)), pieces = dictate(audio(clip), &ms).text;
        std::println("    {}: {:.1f} ms after the end, {:.1f}% other words than in one piece", clip, ms, 100 * word_errors(text, pieces));
        CHECK(word_errors(text, pieces) < 0.02);
        // With live words.
        int         changes = 0;
        std::string last;
        const auto  with_live = dictate(audio(clip), &ms, { .speech = {}, .live = [&](const std::string & t) { ++changes, last = t; } }).text;
        std::println("    with live words: {:.1f} ms, {} changes, {:.1f}% other words at the end", ms, changes, 100 * word_errors(text, last));
        CHECK(with_live == pieces && changes > 3 && word_errors(text, last) < 0.15);
    }
}

TEST("the times of the words") {
    const auto & pcm = audio(kClips[1]);
    const auto   t   = wait(speech().transcribe(copy(pcm), { .language = "", .vocabulary = {}, .word_times = true }));
    if (!CHECK(t && t->words.size() == split_words(t->text).size())) return;
    CHECK(std::ranges::is_sorted(t->words, {}, &SpokenWord::start_ms) && t->words[0].start_ms < 2'000 && t->words.back().end_ms > 9'000 && t->words.back().end_ms <= samples_to_ms(pcm.size()) + 400);
    CHECK(std::ranges::all_of(t->words, [&](const SpokenWord & w) { return w.end_ms >= w.start_ms && t->text.contains(trim(w.text)); }));
}

TEST("silence after the last word changes nothing") {
    const auto & pcm  = audio(kClips[1]);
    const auto   text = offline(pcm);
    for (const float noise : { 0.0f, 0.001f }) {
        for (const size_t ms : { 100, 400, 900, 2500 }) {
            auto longer = pcm;
            for (size_t i = 0; i < ms * 16; ++i) longer.push_back(uniform(-noise, noise));
            CHECK_EQ(dictate(longer).text, text);
        }
    }
}

TEST("a quiet microphone loses no words") {
    // A phrase, a pause to think, and the rest, in a room with some noise.
    std::vector<float> sound(audio(kClips[0]));
    sound.resize(sound.size() + ms_to_samples(1200));
    sound.append_range(audio(kClips[1]));
    for (float & x : sound) x += uniform(-0.003f, 0.003f);
    for (const float volume : { 1.f, 0.1f, 0.01f, 0.004f }) {
        auto pcm = sound;
        for (float & x : pcm) x *= volume;
        std::string  live;
        const auto   whole = offline(pcm), plain = dictate(pcm).text, with_live = dictate(pcm, nullptr, { .speech = {}, .live = [&](const std::string & t) { live = t; } }).text;
        const double level = 20 * std::log10(level_of(pcm).rms);
        std::println("    voice at {:.0f} dB: {} words, {:.1f}% other words than in one piece", level, words(plain).size(), 100 * word_errors(whole, plain));
        CHECK(words(whole).size() > 30 && word_errors(whole, plain) < 0.05 && with_live == plain && word_errors(whole, live) < 0.2);
    }
}

TEST("nobody spoke") {
    for (const float level : { 0.0f, 0.001f, 0.01f }) {
        std::vector<float> noise(48'000);
        for (float & x : noise) x = uniform(-level, level);
        CHECK_EQ(dictate(noise).text, "");
    }
}

TEST("long audio") {
    const auto & pcm = audio("speech.aiff");
    CHECK(pcm.size() > 100 * 16'000);
    const auto   start = Clock::now();
    std::vector<double> parts;
    const auto          t = wait(transcribe_long(speech(), copy(pcm), {}, {}, [&](double part) { parts.push_back(part); }));
    std::println("    {:.0f} s of audio in {:.0f} ms, {} pieces, {:.1f}% other words than in one piece", static_cast<double>(pcm.size()) / 16'000, ms_since(start), parts.size(), 100 * word_errors(offline(pcm), text_of(t)));
    CHECK(parts.size() > 2 && parts.back() == 1.0 && word_errors(offline(pcm), text_of(t)) < 0.03);
}

TEST("a cancel ends the work") {
    std::stop_source   stop;
    std::optional<Result<Transcript>> result;
    start([](Pcm pcm, std::stop_token s, auto & to) -> Task<> { to = co_await transcribe_long(speech(), pcm, {}, s); }(copy(audio("speech.aiff")), stop.get_token(), result));
    CHECK(!run_until([&] { return result.has_value(); }, 0.03));
    const auto start = Clock::now();
    stop.request_stop();
    CHECK(run_until([&] { return result.has_value(); }));
    std::println("    the engine stops after {:.0f} ms", ms_since(start));
    CHECK(ms_since(start) < 300 && !*result && result->error() == kCancelled);
    CHECK(words(offline(audio(kClips[0]))).size() > 5);
}

TEST("another model during a dictation") {
    const TempFolder dir;
    const auto       text = offline(audio(kClips[1]));
    CHECK(::clonefile(kModel.c_str(), (dir / "other.gguf").c_str(), 0) == 0);
    const double before = footprint_mb();
    {
        TakeTranscriber take(speech(), {});
        take.feed(audio(kClips[1]));
        speech().load({ .path = dir / "other.gguf" });
        CHECK(!run_until([] { return speech().state() == Speech::State::ready; }, 1));  // The dictation keeps its model.
        CHECK(speech().model().path == kModel && text_of(wait(take.finish())) == text);
    }
    CHECK(run_until([] { return speech().state() == Speech::State::ready; }, 30) && speech().model().path == dir / "other.gguf");
    CHECK_EQ(offline(audio(kClips[1])), text);
    std::println("    {:.0f} MB with the first model, {:.0f} MB with the second one", before, footprint_mb());
    CHECK(footprint_mb() < before + 30);

    // A download that is not complete does not replace the model.
    CHECK(::clonefile(kModel.c_str(), (dir / "short.gguf").c_str(), 0) == 0 && ::truncate((dir / "short.gguf").c_str(), 400'000'000) == 0);
    speech().load({ .path = dir / "short.gguf" });
    CHECK(run_until([] { return speech().state() == Speech::State::ready; }, 30) && !speech().error().empty() && speech().model().path == dir / "other.gguf");
    CHECK_EQ(offline(audio(kClips[1])), text);
}

TEST("without the GPU") {
    load(speech(), { .path = kModel, .gpu = false });
    const auto text = offline(audio(kClips[0]));
    load(speech(), { .path = kModel });
    CHECK(word_errors(offline(audio(kClips[0])), text) < 0.1);
}

}  // namespace cex
