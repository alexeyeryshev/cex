#include "audio/file.hpp"
#include "audio/pauses.hpp"
#include "base/paths.hpp"
#include "base/text.hpp"
#include "check.hpp"
#include "drop/transcriber.hpp"

#include <arpa/inet.h>
#include <atomic>
#include <cmath>
#include <fcntl.h>
#include <mutex>
#include <numeric>
#include <stdexcept>
#include <sys/socket.h>
#include <sys/stat.h>
#include <thread>

namespace cex {
namespace {

// The text of a temporary file goes to another folder. So this folder is not in /tmp, also if the repository is there.
struct WorkFolder {
    std::string path;
    WorkFolder() {
        (void) make_folders("build");
        std::string name = real_path("build").starts_with("/private/") ? home_path("Library/Caches/cex-drop-test-XXXXXX") : "build/drop-test-XXXXXX";
        if (!::mkdtemp(name.data())) throw std::runtime_error("cannot make " + name);  // The destructor deletes only its own folder.
        path = real_path(name);
    }
    ~WorkFolder() { (void) remove_tree(path); }
    std::string operator/(std::string_view name) const { return std::format("{}/{}", path, name); }
};

// Each word is a tone of 240 ms, and one second of quiet noise is after it.
std::vector<float> say(int words, float volume = 0.3f) {
    std::vector<float> out;
    for (int w = 0; w < words; ++w) {
        for (size_t i = 0; i < ms_to_samples(240); ++i) out.push_back(volume * std::sin(static_cast<float>(i) * 0.2f));
        for (size_t i = 0; i < ms_to_samples(1000); ++i) out.push_back(uniform(-0.0004f, 0.0004f));
    }
    return out;
}
int count_words(std::span<const float> pcm) {
    int  n     = 0;
    bool sound = false;
    for (; pcm.size() >= 320; pcm = pcm.subspan(320))
        if (const bool now = level_of(pcm.first(320)).rms > 0.02f; std::exchange(sound, now) != now) n += now;
    return n;
}

// An engine without a model. It writes how many words are in a piece.
struct Fake {
    std::atomic<int>         runs = 0, opened = 0, slow_ms = 0;
    std::atomic<double>      run_ms = 0;
    std::atomic<bool>        busy   = false;
    std::mutex               lock;
    std::string              answer, error;  // Replaces the number of the words.
    std::vector<std::string> languages;

    void clear() {
        const std::lock_guard g(lock);  // The engine of the test before can still work.
        runs = opened = slow_ms = 0, run_ms = 0, answer.clear(), error.clear(), languages.clear();
    }
} fake;

struct FakeModel final : Recognizer {
    SpeechInfo         info_{ .architecture = "parakeet" };
    const SpeechInfo & info() const override { return info_; }
    Result<Transcript> run(std::span<const float> pcm, const SpeechOptions & options, std::stop_token stop) override {
        fake.busy = true;
        for (int i = fake.slow_ms; i > 0 && !stop.stop_requested(); --i) std::this_thread::sleep_for(1ms);
        fake.busy = false;
        if (stop.stop_requested()) return std::unexpected(kCancelled);
        ++fake.runs;
        const std::lock_guard g(fake.lock);
        fake.languages.push_back(options.language);
        if (!fake.error.empty()) return fail("{}", fake.error);
        return Transcript{ .text = fake.answer.empty() ? std::format(" {} ", count_words(pcm)) : fake.answer, .run_ms = fake.run_ms };
    }
    Result<>                           begin(const SpeechOptions &) override { return fail("no live text"); }
    Result<std::optional<std::string>> feed(std::span<const float>, std::stop_token) override { return std::nullopt; }
    Result<Transcript>                 finish(std::stop_token) override { return Transcript{}; }
    void                               reset() override {}
};
Result<const EngineLibrary *> library() {
    static constexpr EngineLibrary kLibrary{ .open = [](const LoadOptions & o) -> Result<std::unique_ptr<Recognizer>> {
                                                ++fake.opened;
                                                if (o.path.contains("bad")) return fail("a bad file");
                                                return std::make_unique<FakeModel>();
                                            },
                                             .transcribe_file = nullptr };
    return &kLibrary;
}

// A server that takes a connection and never answers.
struct SilentServer {
    Fd          socket{ ::socket(AF_INET, SOCK_STREAM, 0) };
    std::string url;
    SilentServer() {
        sockaddr_in a{ .sin_len = sizeof a, .sin_family = AF_INET, .sin_port = 0, .sin_addr = { htonl(INADDR_LOOPBACK) }, .sin_zero = {} };
        socklen_t   n = sizeof a;
        CHECK(::bind(socket.fd, reinterpret_cast<sockaddr *>(&a), n) == 0 && ::listen(socket.fd, 4) == 0);
        ::getsockname(socket.fd, reinterpret_cast<sockaddr *>(&a), &n);
        url = std::format("http://127.0.0.1:{}/model.gguf", ntohs(a.sin_port));
    }
};

struct App {
    WorkFolder       dir;
    SilentServer     server;
    ModelOffer       offer{ .id = "one", .name = "One", .file = "one.gguf", .url = server.url, .sha256 = std::string_view("0000000000000000000000000000000000000000000000000000000000000000"), .bytes = 2'000'000 };
    SettingsStore    settings{ dir / "settings.json" };
    Models           models;
    Speech           speech{ library };
    int              loads = 0;
    FileTranscriber  files{ speech, models,
                           { .load_model = [this] { ++loads, speech.load({ .path = models.selected()->path }); }, .options = [] { return SpeechOptions{ .language = "tr" }; } },
                           dir / "Downloads" };
    std::vector<std::string> states, notes;
    Subscription             on_change = files.changed.connect([this] { states.push_back(files.status()); }), on_note = files.note.connect([this](const std::string & s) { notes.push_back(s); });

    explicit App(std::string_view model = "parakeet.gguf") : models(settings, { .own = dir / "own", .hex = dir / "hex", .offers = { offer }, .loopback = true }) {
        fake.clear();
        (void) make_folders(dir / "own"), (void) make_folders(dir / "talks"), (void) make_folders(dir / "Downloads");
        if (!model.empty()) add_model(model);
    }
    void add_model(std::string_view name) {
        std::string  bytes = "GGUF";
        const auto   put   = [&](auto v) { bytes.append(reinterpret_cast<const char *>(&v), sizeof v); };
        const auto   text  = [&](std::string_view s) { put(uint64_t{ s.size() }), bytes += s; };
        put(uint32_t{ 3 }), put(uint64_t{ 0 }), put(uint64_t{ 1 }), text("general.architecture"), put(uint32_t{ 8 }), text("parakeet");
        bytes.resize(1'100'000, 'x');
        CHECK(write_file(dir / std::format("own/{}", name), bytes));
        models.refresh();
    }
    std::string talk(std::string_view name, int words) const {
        const std::string path = dir / std::format("talks/{}", name);
        CHECK(write_wav(path, say(words)));
        return path;
    }
    std::string text(std::string_view name) const { return read_file(dir / std::format("talks/{}", name)).value_or("(no file)"); }
    void        add(std::initializer_list<std::string> paths) { files.add(std::vector(paths)); }
    bool        finish() { return run_until([&] { return !files.working(); }, 20); }
    bool        saw(std::string_view state) const { return std::ranges::contains(states, state); }
};

}  // namespace

// --- The text file ----------------------------------------------------------------------------------------------

TEST("the name of the text file") {
    const WorkFolder  dir;
    const std::string downloads = dir / "Downloads", talks = dir / "talks";
    CHECK(make_folders(downloads) && make_folders(talks));
    const auto name = [&](std::string_view source) {
        const auto saved = save_transcript(source.starts_with('/') ? std::string(source) : talks + "/" + std::string(source), "Hello.", downloads);
        if (!saved) return std::string("(nothing)");
        CHECK_EQ(read_file(saved->path).value_or(""), "Hello.\n");
        CHECK_EQ(folder_of(saved->path), saved->in_downloads ? downloads : talks);
        return (saved->in_downloads ? "Downloads/" : "") + file_name(saved->path);
    };
    CHECK_EQ(name("talk.m4a"), "talk.txt");
    CHECK_EQ(name("talk.mp4"), "talk 2.txt");
    CHECK_EQ(name("talk.wav"), "talk 3.txt");
    CHECK_EQ(name("Ünïcode. talk .part1.WAV"), "Ünïcode. talk .part1.txt");
    CHECK_EQ(name(" .wav"), "transcript.txt");
    CHECK_EQ(name("...wav"), "transcript 2.txt");
    CHECK_EQ(name(".wav"), ".wav.txt");
    CHECK_EQ(name("no dot"), "no dot.txt");
    // The text of a temporary file must not go away with it.
    for (const auto path : { "/tmp/a.wav", "/private/tmp/x/a.wav", "/var/folders/zz/a.wav", "/private/var/folders/zz/a.wav" }) CHECK(name(path).starts_with("Downloads/a"));
    // A link is not a free name, also if its target does not exist.
    CHECK(::symlink((dir / "outside.txt").c_str(), (talks + "/link.txt").c_str()) == 0);
    CHECK_EQ(name("link.wav"), "link 2.txt");
    CHECK(!file_exists(dir / "outside.txt"));
    // A folder without the right to write.
    CHECK(::chmod(talks.c_str(), 0500) == 0);
    CHECK_EQ(name("read-only.wav"), "Downloads/read-only.txt");
    CHECK(::chmod(downloads.c_str(), 0500) == 0);
    CHECK_EQ(name("read-only.wav"), "(nothing)");
    ::chmod(talks.c_str(), 0700), ::chmod(downloads.c_str(), 0700);
}

// --- The queue --------------------------------------------------------------------------------------------------

TEST("one short file") {
    App app;
    app.add({ app.talk("talk.wav", 4) });
    CHECK(app.finish());
    CHECK_EQ(app.text("talk.txt"), "4\n");
    CHECK(app.states == std::vector<std::string>{ "Queued talk.wav for transcription…", "Waiting for model… (1 queued)", "Queued talk.wav for transcription…", "Decoding talk.wav…", "Transcribing talk.wav…", "" });
    CHECK(app.notes == std::vector<std::string>{ "Queued talk.wav for transcription…", "Saved transcript talk.txt" });
    CHECK(app.loads == 1 && fake.languages == std::vector<std::string>{ "tr" });
    // The model stays in memory, so the next file starts at once.
    app.states.clear();
    app.add({ app.talk("a name that is longer than thirty-six bytes.wav", 2) });
    CHECK(app.finish() && app.loads == 1);
    CHECK_EQ(app.states.at(1), "Decoding a name that is longer than thirty……");
    CHECK_EQ(app.notes.back(), "Saved transcript a name that is longer than thirty-six byt…");
}
TEST("a long file shows its progress") {
    App app;
    const auto talk = app.talk("long.wav", 85);  // 105 seconds.
    for (const auto & [ms, left] : { std::pair(5'000.0, "~5s left"), { 45'000.0, "~45s left" }, { 120'000.0, "~2m left" }, { 135'000.0, "~2m 15s left" }, { 635'000.0, "~11m left" } }) {
        fake.run_ms = ms;
        app.states.clear();
        app.add({ talk });
        CHECK(app.finish());
        CHECK(app.saw("Transcribing long.wav (1/3)…") && app.saw(std::format("Transcribing long.wav (3/3, {})…", left)));
    }
    int words = 0;
    for (const auto part : split_words(app.text("long.txt"))) words += parse_number<int>(part).value_or(0);
    CHECK(words == 85 && fake.runs == 15);
}
TEST("many files give one message") {
    App app;
    CHECK(write_file(app.dir / "talks/bad.wav", "not audio"));
    const auto one = app.talk("one.wav", 1), two = app.talk("two.wav", 2);
    app.add({ one, app.dir / "talks/bad.wav", two, one, two });  // The last two are here already.
    CHECK(app.notes.size() == 3 && app.notes[0] == "Queued one.wav for transcription…");
    CHECK(app.finish());
    CHECK(app.text("one.txt") == "1\n" && app.text("two.txt") == "2\n" && !file_exists(app.dir / "talks/one 2.txt"));
    CHECK(app.saw("Waiting for model… (3 queued)") && app.saw("Transcribing one.wav… (2 queued)") && app.saw("Decoding bad.wav… (1 queued)"));
    CHECK_EQ(app.notes.back(), "Transcribed 2 file(s) (1 failed: Could not decode audio file bad.wav)");
    // The next batch counts from zero.
    app.add({ one });
    CHECK(app.finish());
    CHECK_EQ(app.notes.back(), "Saved transcript one 2.txt");
}
TEST("files that cannot work") {
    App app;
    app.add({ app.dir / "talks/notes.txt", app.dir / "talks/.wav", app.dir / "talks/x.wav\nx.wav" });
    CHECK(!app.files.working() && app.notes.size() == 2);
    CHECK_EQ(app.notes[0], "Unsupported audio file (expected WAV, MP3, M4A, AAC, FLAC, CAF, AIFF, MP4, or MOV).");
    const auto result = [&](const std::string & path) {
        app.add({ path });
        CHECK(app.finish());
        return app.notes.back();
    };
    CHECK_EQ(result(app.dir / "talks/missing.wav"), "Could not decode audio file missing.wav");
    CHECK(write_wav(app.dir / "talks/nothing.wav", {}));
    CHECK_EQ(result(app.dir / "talks/nothing.wav"), "No audio samples found in nothing.wav");
    // Models write such a phrase for the noise of a room.
    fake.answer = "Thank you.";
    std::vector<float> room(48'000);
    for (float & v : room) v = uniform(-0.0004f, 0.0004f);
    CHECK(write_wav(app.dir / "talks/quiet.wav", room));
    CHECK_EQ(result(app.dir / "talks/quiet.wav"), "Saved empty transcript quiet.txt (no speech detected)");
    CHECK_EQ(app.text("quiet.txt"), "\n");
    // The model does not see digital silence.
    const int runs = fake.runs;
    CHECK(write_wav(app.dir / "talks/mute.wav", std::vector<float>(100 * kSampleRate)));
    CHECK(result(app.dir / "talks/mute.wav") == "Saved empty transcript mute.txt (no speech detected)" && fake.runs == runs);
    CHECK_EQ(result(app.talk("thanks.wav", 2)), "Saved transcript thanks.txt");
    fake.error = "the engine has a problem with a very long description that nobody wants to read";
    CHECK_EQ(result(app.talk("error.wav", 2)), "Could not transcribe error.wav: the engine has a problem with a very long description tha…");
    fake.error.clear();
    // Five hours, but the disk has only the header.
    const auto     big = app.talk("big.wav", 1);
    const Fd       file(::open(big.c_str(), O_RDWR));
    const uint32_t size = 5 * 3600 * 32'000, all = size + 36;
    CHECK(::ftruncate(file.fd, 44 + off_t{ size }) == 0 && write_all(file.fd, &size, 4, 40) && write_all(file.fd, &all, 4, 4));
    CHECK_EQ(result(big), "big.wav is too long for file transcription (max 4 hours)");
}
TEST("the queue has a limit") {
    App app;
    app.files.pause(true);
    std::vector<std::string> paths;
    for (int i = 0; i < 18; ++i) paths.push_back(app.talk(std::format("{}.wav", i), 1));
    app.files.add(paths);
    CHECK_EQ(app.notes.back(), "Transcription queue is full (max 16 files).");
    CHECK(run_until([&] { return app.files.status() == "Queued 16 files for transcription…"; }));
    app.files.cancel();
    CHECK(app.notes.back() == "Cleared queued audio" && !app.files.working() && app.files.status().empty());
}
TEST("files wait for a model") {
    App app("");
    app.add({ app.talk("one.wav", 1) });
    CHECK(app.files.status() == "No speech model — select or download one (1 queued)" && app.loads == 0);
    app.models.download("one");
    CHECK_EQ(app.files.status(), "Waiting for model download… (1 queued)");
    app.add({ app.talk("two.wav", 2) });
    CHECK_EQ(app.files.status(), "Waiting for model download… (2 queued)");
    app.models.cancel_download();
    CHECK_EQ(app.files.status(), "No speech model — select or download one (2 queued)");

    // A model that does not start gets one attempt, until the user drops a file or takes another model.
    app.add_model("bad.gguf");
    CHECK(app.loads == 1 && app.files.status() == "Waiting for model… (2 queued)");
    CHECK(run_until([&] { return app.speech.state() == Speech::State::failed; }));
    CHECK_EQ(app.files.status(), "No speech model — select or download one (2 queued)");
    app.models.changed();
    CHECK_EQ(app.loads, 1);
    app.add({ app.talk("three.wav", 3) });
    CHECK(app.loads == 2 && run_until([&] { return app.speech.state() == Speech::State::failed; }));
    app.add_model("good.gguf");
    app.models.select(*app.models.find("good.gguf"));
    CHECK(app.finish() && app.loads == 3);
    CHECK(app.text("one.txt") == "1\n" && app.text("three.txt") == "3\n");
    CHECK_EQ(app.notes.back(), "Transcribed 3 file(s)");
}
TEST("the model comes back after the app freed it") {
    App        app;
    const auto talk = app.talk("long.wav", 85);
    app.add({ talk });
    CHECK(run_until([&] { return fake.runs == 1; }));
    app.speech.unload();
    CHECK(app.finish() && app.loads == 2);
    CHECK_EQ(app.notes.back(), "Saved transcript long.txt");
    int words = 0;  // Without a model, the app does not know the best length of a piece. But no word is lost.
    for (const auto part : split_words(app.text("long.txt"))) words += parse_number<int>(part).value_or(0);
    CHECK_EQ(words, 85);
}
TEST("a dictation interrupts a piece, and the piece runs again") {
    App app;
    fake.slow_ms = 10'000;
    app.add({ app.talk("one.wav", 3) });
    CHECK(run_until([&] { return fake.busy.load(); }));
    app.files.pause(true);
    CHECK(run_until([&] { return !fake.busy; }, 1));
    fake.slow_ms = 0;
    CHECK(!run_until([&] { return !app.files.working(); }, 0.05));
    CHECK(fake.runs == 0 && app.files.status() == "Transcribing one.wav…");
    app.files.pause(false);
    CHECK(app.finish() && fake.runs == 1 && app.text("one.txt") == "3\n");
}
TEST("a cancel, and a new file after it") {
    App        app;
    const auto one = app.talk("one.wav", 1), two = app.talk("two.wav", 2);
    fake.slow_ms = 10'000;
    app.files.cancel();
    CHECK(app.notes.empty());
    app.add({ one, two });
    CHECK(run_until([&] { return fake.busy.load(); }));
    app.files.cancel();
    CHECK(app.notes.back() == "Cancelled file transcription" && !app.files.working() && app.files.status().empty());
    fake.slow_ms = 0;
    app.add({ two });
    CHECK(app.finish());
    CHECK(app.text("two.txt") == "2\n" && !file_exists(app.dir / "talks/one.txt") && !file_exists(app.dir / "talks/two 2.txt"));
}
TEST("the app can end at any time") {
    for (int i = 0; i < 40; ++i) {
        App app;
        fake.slow_ms = i % 3 * 5;
        app.files.pause(i % 8 == 7);
        app.add({ app.talk("one.wav", 1), app.talk("long.wav", 60) });
        (void) run_until([&] { return !app.files.working(); }, i * 0.002);
    }
    CHECK(!run_until([] { return false; }, 0.1));  // The coroutines end without the object.
}

}  // namespace cex
