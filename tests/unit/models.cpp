#include "models/models.hpp"

#include "base/async.hpp"
#include "base/paths.hpp"
#include "base/text.hpp"
#include "check.hpp"
#include "models/model_file.hpp"

#include <arpa/inet.h>
#include <atomic>
#include <deque>
#include <fcntl.h>
#include <functional>
#include <set>
#include <sys/file.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <thread>

namespace cex {
namespace {

// Makes the header of a GGUF file.
struct Gguf {
    std::string bytes;
    uint64_t    count = 0;

    explicit Gguf(uint32_t version = 3) { add(0x46554747u), add(version), add(uint64_t{ 0 }), add(uint64_t{ 0 }); }
    template <class T> Gguf & add(T value) { return bytes.append(reinterpret_cast<const char *>(&value), sizeof value), *this; }
    Gguf & text(std::string_view s) { return add(uint64_t{ s.size() }), bytes += s, *this; }
    Gguf & key(std::string_view name, uint32_t type) {
        ++count;
        std::memcpy(bytes.data() + 16, &count, sizeof count);
        return text(name).add(type);
    }
    Gguf & model(std::string_view architecture, std::string_view name) { return key("general.architecture", 8).text(architecture).key("general.name", 8).text(name); }
    Gguf & streams(bool value) { return key("stt.capability.streaming", 7).add(static_cast<uint8_t>(value)); }
};
ModelHeader read(const Gguf & g) { return read_model_header({ reinterpret_cast<const uint8_t *>(g.bytes.data()), g.bytes.size() }); }

std::string padded(const Gguf & g, size_t size = 1'100'000) {
    std::string out = g.bytes;
    out.resize(size, 'x');
    return out;
}

// Two folders of models, and the settings.
struct Library {
    const TempFolder dir;
    SettingsStore    settings{ dir / "settings.json" };
    Models::Places   places{ .own = dir / "own", .hex = dir / "hex", .offers = {}, .loopback = true };

    Library() { (void) make_folders(places.own), (void) make_folders(places.hex); }
    std::string own(std::string_view file) const { return places.own + "/" + std::string(file); }
    std::string hex(std::string_view file) const { return places.hex + "/" + std::string(file); }
    static void put(const std::string & path, std::string_view data) { CHECK(write_file(path, data)); }
};
std::vector<std::string> names_of(const Models & models) {
    std::vector<std::string> out;
    for (const Model & m : models.installed()) out.push_back(m.name);
    return out;
}

// An HTTP server on this Mac. It asks `answer` for the reply to each request, and closes the connection after the reply.
class Server : NoCopy {
  public:
    struct Request {
        std::string path, text;
        size_t      from = 0;  // Of the header "Range".
    };
    struct Reply {
        std::string status, headers, body;
        size_t      send = SIZE_MAX;  // Ends the connection after so many bytes of the body.
        int         slow_ms = 0;      // Waits before each 64 KiB.
    };
    explicit Server(std::function<Reply(const Request &)> answer) : answer_(std::move(answer)), socket_(::socket(AF_INET, SOCK_STREAM, 0)) {
        socklen_t n = sizeof address_;
        CHECK(::bind(socket_.fd, reinterpret_cast<sockaddr *>(&address_), n) == 0 && ::listen(socket_.fd, 8) == 0);
        ::getsockname(socket_.fd, reinterpret_cast<sockaddr *>(&address_), &n);
        thread_ = std::thread([this] {
            while (!stop_) serve(Fd(::accept(socket_.fd, nullptr, nullptr)));
        });
    }
    ~Server() {
        stop_ = true;
        const Fd c(::socket(AF_INET, SOCK_STREAM, 0));  // A new connection ends `accept`.
        ::connect(c.fd, reinterpret_cast<sockaddr *>(&address_), sizeof address_);
        ::shutdown(c.fd, SHUT_RDWR);
        thread_.join();
    }
    [[nodiscard]] std::string url(std::string_view path) const { return std::format("http://127.0.0.1:{}{}", ntohs(address_.sin_port), path); }
    std::atomic<int>          requests = 0;

    // Serves a file, also from a place in the middle.
    static Reply file(const std::string & data, const Request & r) {
        if (!r.from) return { .status = "200 OK", .headers = "", .body = data };
        if (r.from >= data.size()) return { .status = "416 Range Not Satisfiable", .headers = "", .body = "" };
        return { .status = "206 Partial Content", .headers = std::format("Content-Range: bytes {}-{}/{}\r\n", r.from, data.size() - 1, data.size()), .body = data.substr(r.from) };
    }

  private:
    void serve(const Fd & c) {
        ::setsockopt(c.fd, SOL_SOCKET, SO_NOSIGPIPE, &kOn, sizeof kOn);
        Request r;
        char    block[4096];
        while (!r.text.contains("\r\n\r\n")) {
            const ssize_t n = ::recv(c.fd, block, sizeof block, 0);
            if (n <= 0) return;
            r.text.append(block, static_cast<size_t>(n));
        }
        ++requests;
        r.path = r.text.substr(4, r.text.find(' ', 4) - 4);
        if (const size_t at = find_ascii(r.text, "\r\nrange: bytes="); at != std::string::npos) r.from = std::strtoull(r.text.c_str() + at + 15, nullptr, 10);
        const Reply       reply = answer_(r);
        const std::string head  = std::format("HTTP/1.1 {}\r\nContent-Length: {}\r\nConnection: close\r\n{}\r\n", reply.status, reply.body.size(), reply.headers);
        const std::string all   = head + reply.body.substr(0, reply.send);
        for (size_t at = 0; at < all.size();) {
            if (reply.slow_ms) std::this_thread::sleep_for(std::chrono::milliseconds(reply.slow_ms));
            const ssize_t n = ::send(c.fd, all.data() + at, std::min<size_t>(all.size() - at, 1 << 16), 0);
            if (n <= 0) return;
            at += static_cast<size_t>(n);
        }
        // After a lost connection, macOS drops the bytes that nobody read yet.
        if (reply.send < reply.body.size()) std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    static constexpr int                    kOn = 1;
    std::function<Reply(const Request &)>   answer_;
    Fd                                      socket_;
    sockaddr_in                             address_{ .sin_len = sizeof(sockaddr_in), .sin_family = AF_INET, .sin_port = 0, .sin_addr = { htonl(INADDR_LOOPBACK) }, .sin_zero = {} };
    std::atomic<bool>                       stop_ = false;
    std::thread                             thread_;
};

std::string noise(size_t bytes) {
    std::string out(bytes, '\0');
    for (char & c : out) c = static_cast<char>(rng()());
    return out;
}

// A model on the server, and the app that downloads it.
struct Shop : Library {
    const std::string            data = noise(3'000'000), sum = sha256(data);
    std::deque<std::string>      urls;  // The offers point to them.
    std::unique_ptr<Models>      models;
    std::vector<std::string>     ready;
    std::vector<Download::Phase> phases;
    Subscription                 a, b;

    void open(const std::string & url, std::string_view checksum = {}, std::string_view file = "tiny.gguf") {
        a = {}, b = {}, models.reset();
        urls.push_back(url);
        urls.push_back(std::string(checksum.empty() ? sum : checksum));
        places.offers = { { .id = "tiny", .name = "Tiny", .file = file, .url = urls[urls.size() - 2], .sha256 = urls.back(), .bytes = data.size() } };
        models        = std::make_unique<Models>(settings, places);
        a             = models->downloaded.connect([this](const std::string & id) { ready.push_back(id); });
        b             = models->changed.connect([this] {
            if (const auto & d = models->current(); d && (phases.empty() || phases.back() != d->phase)) phases.push_back(d->phase);
        });
    }
    // Downloads and waits for the end. The result is the error, or empty.
    std::string get() {
        models->download("tiny");
        CHECK(run_until([&] { return !models->current() || models->current()->phase == Download::Phase::failed; }, 20));
        return models->current() ? models->current()->error : "";
    }
    [[nodiscard]] std::string file() const { return read_file(own("tiny.gguf")).value_or(""); }
    [[nodiscard]] int64_t     part() const { return file_info(own("tiny.gguf.partial")).value_or(FileInfo{ .name = "", .size = -1 }).size; }
};

}  // namespace

TEST("the catalog has 22 pinned models") {
    CHECK_EQ(speech_offers().size(), 22u);
    std::set<std::string> seen;
    const auto            hex_digits = [](std::string_view s, size_t n) { return s.size() == n && s.find_first_not_of("0123456789abcdef") == s.npos; };
    for (const ModelOffer & o : speech_offers()) {
        CHECK(seen.insert(std::string(o.id)).second && seen.insert(lower_ascii(o.file)).second);
        CHECK(!o.name.empty() && !o.detail.empty() && o.bytes > 200'000'000 && hex_digits(o.sha256, 64));
        const size_t at = o.url.find("/resolve/");
        CHECK(o.url.starts_with("https://huggingface.co/") && at != o.url.npos && hex_digits(o.url.substr(at + 9, 40), 40) && o.url[at + 49] == '/');
        CHECK_EQ(name_of(family_of("", o.file)), name_of(o.family));
        CHECK_EQ(streams_by_name(o.file), o.streams);
        CHECK(is_speech_file(o.file) && offer_of(o.file) == &o);
    }
    CHECK_EQ(size_label(speech_offers()[0].bytes), "697 MB");
    CHECK_EQ(size_label(speech_offers()[1].bytes), "2.2 GB");
    CHECK_EQ(size_label(cleanup_offer().bytes), "29 MB");
    CHECK(speech_offers()[0].family == ModelFamily::parakeet && speech_offers()[1].family == ModelFamily::cohere);  // The guide shows these two.
    CHECK(offer_of("KB-WHISPER-MEDIUM-Q5_0.BIN")->url.ends_with("/resolve/0abe10b9d7f75d0902656e5c06c5c4d549604dc5/ggml-model-q5_0.bin"));
    CHECK(!offer_of("tokenizer.bin") && !offer_of(""));

    // What the list says about each model.
    CHECK_EQ(model_badge("parakeet-unified-en-0.6b-Q8_0.gguf", true), "English · Live");
    CHECK_EQ(model_badge("nemotron-3.5-asr-streaming-0.6b-Q8_0.gguf", true), "27 langs · Live");
    CHECK_EQ(model_badge("whisper-large-v3-turbo-Q8_0.gguf", false), "99 langs");
    CHECK(model_badge("my-custom.gguf", true) == "Live" && model_badge("my-custom.gguf", false).empty());

    const ModelOffer & o    = speech_offers()[0];
    const auto         path = o.url.substr(22);
    CHECK_EQ(download_url(o, " https://mirror.example/hf// "), "https://mirror.example/hf" + std::string(path));
    for (const auto bad : { "", "http://mirror.example", "https://", "https://a@b.example", "https://b.example/?x", "https://b.example/ x", "mirror.example" }) CHECK_EQ(download_url(o, bad), o.url);
    CHECK_EQ(download_url(cleanup_offer(), "https://mirror.example"), cleanup_offer().url);
}

TEST("languages of the models") {
    CHECK_EQ(language_name(""), "Auto");
    CHECK_EQ(language_name("tr"), "Turkish");
    CHECK_EQ(language_name("zz"), "zz");
    const struct { std::string_view file, setting, want; } kCases[] = {
        { "whisper-large-v3-turbo-Q8_0.gguf", "tr", "tr" },
        { "Qwen3-ASR-1.7B-Q8_0.gguf", "tr", "tr" },
        { "nemotron-3.5-asr-streaming-0.6b-Q8_0.gguf", "tr", "tr-TR" },
        { "nemotron-3.5-asr-streaming-0.6b-Q8_0.gguf", "tr-tr", "tr-TR" },
        { "nemotron-3.5-asr-streaming-0.6b-Q8_0.gguf", "he", "" },
        { "cohere-transcribe-2.0-Q8_0.gguf", "tr", "" },
        { "parakeet-tdt-0.6b-v3-Q8_0.gguf", "tr", "" },
        { "parakeet-tdt-0.6b-v3-Q8_0.gguf", "de", "" },  // This model takes no hint.
        { "whisper-large-v3-turbo-Q8_0.gguf", "fil", "tl" },
        { "whisper-large-v3-turbo-Q8_0.gguf", "nb", "no" },
        { "Qwen3-ASR-1.7B-Q8_0.gguf", "zh", "" },
        { "Qwen3-ASR-0.6B-Q8_0.gguf", "zh", "" },
        { "Qwen3-ASR-1.7B-Q8_0.gguf", "yue", "yue" },
        { "ivrit-whisper-large-v3-turbo-Q8_0.gguf", "auto", "he" },
        { "QwenCleo-ASR-1.7B-Q8_0.gguf", "auto", "ar" },
        { "ggml-model-q5_0.bin", "auto", "no" },
        { "kb-whisper-medium-q5_0.bin", "de", "sv" },
        { "cohere-transcribe-03-2026-Q8_0.gguf", "auto", "en" },
        { "cohere-transcribe-03-2026-Q8_0.gguf", "tr", "en" },
        { "cohere-transcribe-03-2026-Q8_0.gguf", "fr", "fr" },
        { "parakeet-unified-en-0.6b-Q8_0.gguf", "auto", "en" },
        { "my-custom-whisper.gguf", "", "" },
        { "my-custom-whisper.gguf", " TR ", "tr" },
    };
    for (const auto & c : kCases)
        if (!CHECK_EQ(speech_language(c.file, c.setting), c.want)) std::println("    {} {}", c.file, c.setting);

    for (const std::string_view file : { "parakeet-unified-en-0.6b-Q8_0.gguf", "parakeet-tdt-0.6b-v3-Q8_0.gguf", "gigaam-v3-e2e-rnnt-Q8_0.gguf", "ivrit-whisper-large-v3-turbo-Q8_0.gguf", "ggml-model-q5_0.bin",
                                         "granite-speech-5.0-470m-turboctc-multilingual-Q8_0.gguf", "underdog-bark-3.0-pro-Q8_0.gguf", "my-whisper.en.gguf" })
        CHECK(language_choices(file).size() < 2);
    const auto has = [](std::string_view file, std::string_view code) { return std::ranges::contains(language_choices(file), code, &Language::code); };
    const auto all = language_choices("whisper-large-v3-turbo-Q8_0.gguf");
    CHECK(all.size() == 46 && all[0].code == "auto" && all[1].name == "Arabic" && language_choices("my-model.gguf") == all);
    CHECK_EQ(language_choices("nemotron-3.5-asr-streaming-0.6b-Q8_0.gguf").size(), 28u);
    CHECK_EQ(language_choices("koasr-nano-450m-v5.1.3-Q8_0.gguf").size(), 7u);
    CHECK(has("Qwen3-ASR-0.6B-Q8_0.gguf", "tr") && has("nemotron-3.5-asr-streaming-0.6b-Q8_0.gguf", "tr"));
    CHECK(!has("cohere-transcribe-2.0-Q8_0.gguf", "tr") && !has("cohere-transcribe-03-2026-Q8_0.gguf", "auto"));
    CHECK_EQ(shown_language("cohere-transcribe-2.0-Q8_0.gguf", "tr"), "auto");
    CHECK_EQ(shown_language("cohere-transcribe-2.0-Q8_0.gguf", "FR"), "fr");

    for (const std::string_view file : { "nemotron-speech-streaming-en-0.6b-Q8_0.gguf", "underdog_bark_3_clean.gguf", "whisper-small.en-q5.gguf", "model_en.gguf", "model-en" }) CHECK(only_english(file));
    for (const std::string_view file : { "parakeet-tdt-0.6b-v3-Q8_0.gguf", "tokens.gguf", "open-model.gguf", "enhanced.gguf", "" }) CHECK(!only_english(file));
}

TEST("reads the header of a model file") {
    for (const uint32_t version : { 2u, 3u }) {
        const ModelHeader h = read(Gguf(version).model("parakeet", "Parakeet Unified EN 0.6B").streams(true));
        CHECK(h.architecture == "parakeet" && h.name == "Parakeet Unified EN 0.6B" && h.streams == true);
    }
    CHECK(read(Gguf().model("cohere_v2", "Cohere Transcribe 2.0").streams(false)).streams == false);
    CHECK(!read(Gguf().model("qwen3_asr", "Qwen3-ASR 1.7B")).streams);
    // Other values, before and after. The last list continues after the end of the data.
    Gguf g;
    g.key("a", 4).add(7u).key("b", 9).add(8u).add(uint64_t{ 2 }).text("x").text("yy").key("c", 9).add(5u).add(uint64_t{ 3 }).add(uint64_t{ 1 }).add(1u).model("parakeet", "A").streams(true);
    g.key("scores", 9).add(6u).add(uint64_t{ 100'000 }).key("general.name", 8).text("not reached");
    const ModelHeader h = read(g);
    CHECK(h.architecture == "parakeet" && h.name == "A" && h.streams == true);

    // The name is for the user.
    CHECK_EQ(read(Gguf().model("", "  Fluid\tSpeech\nPro  Українська \x01 ")).name, "Fluid Speech Pro Українська");
    CHECK_EQ(count_chars(read(Gguf().model("", std::string(200, 'x'))).name), 65u);
    CHECK_EQ(read(Gguf().model("\xff\xfe", "\xc3\x28")).name, "");

    // Damaged and hostile files.
    for (const uint32_t version : { 0u, 1u, 4u, 99u }) CHECK_EQ(read(Gguf(version).model("parakeet", "X")).architecture, "");
    CHECK_EQ(read(Gguf().key("general.name", 8).add(UINT64_MAX)).name, "");
    CHECK_EQ(read(Gguf().key("a", 9).add(4u).add(UINT64_MAX / 4 + 2).model("parakeet", "X")).architecture, "");
    CHECK_EQ(read(Gguf().key("a", 13).model("parakeet", "X")).architecture, "");
    Gguf deep;
    deep.key("a", 9);
    for (int i = 0; i < 40; ++i) deep.add(9u).add(uint64_t{ 1 });
    CHECK_EQ(read(deep.model("parakeet", "X")).architecture, "");
    CHECK(!read(Gguf().model("a", "b").key("stt.capability.streaming", 4).add(1u)).streams);
    const std::string whole = Gguf().model("parakeet", "Name").streams(true).bytes;
    for (size_t n = 0; n < whole.size(); ++n) (void) read_model_header({ reinterpret_cast<const uint8_t *>(whole.data()), n });
    for (int i = 0; i < 20'000; ++i) {
        std::string bytes = whole;
        for (int k = 0; k < 4; ++k) bytes[rng()() % bytes.size()] = static_cast<char>(rng()());
        (void) read_model_header({ reinterpret_cast<const uint8_t *>(bytes.data()), bytes.size() });
    }
}

TEST("family, streaming, and name of a file") {
    const struct { std::string_view architecture, file; ModelFamily want; } kFamilies[] = {
        { "", "fluid_speech_pro_Q8_0.gguf", ModelFamily::parakeet },        { "", "my-custom-ukrainian-ft-Q8_0.gguf", ModelFamily::unknown },
        { "parakeet", "my-custom.gguf", ModelFamily::parakeet },            { "Nemotron", "my-custom.gguf", ModelFamily::parakeet },
        { "cohere_asr", "custom.gguf", ModelFamily::cohere },               { "qwen3_asr", "custom.gguf", ModelFamily::qwen },
        { "whisper", "custom.gguf", ModelFamily::whisper },                 { "sensevoice", "custom.gguf", ModelFamily::sensevoice },
        { "gigaam", "parakeet-misnamed.gguf", ModelFamily::unknown },       { "unknown", "fluid-speech-pro-Q8_0.gguf", ModelFamily::parakeet },
        { "", "ggml-small.bin", ModelFamily::whisper },
    };
    for (const auto & c : kFamilies)
        if (!CHECK_EQ(name_of(family_of(c.architecture, c.file)), name_of(c.want))) std::println("    {} {}", c.architecture, c.file);
    CHECK(streams_by_name("parakeet-unified-en-0.6b-Q8_0.gguf") && !streams_by_name("custom-parakeet.gguf") && !streams_by_name("unknown-streaming.gguf"));
    CHECK(!is_speech_file("silero-vad-v6.2-F32.gguf") && !is_speech_file("Smart-Turn.gguf") && !is_speech_file("a.gguf.partial") && !is_speech_file("tokenizer.bin") && is_speech_file("A.GGUF"));

    const struct { std::string_view file, want; } kNames[] = {
        { "parakeet-unified-en-0.6b-Q8_0.gguf", "Parakeet 0.6B" },
        { "Qwen3-ASR-1.7B-Q8_0.gguf", "Qwen3 ASR 1.7B" },
        { "cohere-transcribe-2.0-Q8_0.gguf", "Cohere Transcribe 2.0" },
        { "parakeet-fluid-speech-pro-custom-Q8_0.gguf", "Parakeet Fluid Speech Pro Custom" },
        { "fluid-speech-pro-custom-Q4_K_M.gguf", "Fluid Speech Pro Custom" },
        { "fluid-speech-pro-BF16.gguf", "Fluid Speech Pro" },
        { "underdog-bark-3.0-pro-Q8_0.gguf", "Underdog Bark 3.0 Pro" },
        { "модель-укр-custom-Q8_0.gguf", "модель укр Custom" },
        { "q8_0.gguf", "q8_0" },
    };
    for (const auto & c : kNames) CHECK_EQ(name_from_file(c.file), c.want);
}

TEST("finds the models of Cex and of Hex") {
    Library l;
    {
        const Models none(l.settings, l.places);
        CHECK(none.installed().empty() && !none.selected() && !none.find("parakeet") && none.cleanup_folder().empty());
    }
    const std::string fluid = padded(Gguf().model("parakeet", "Fluid Speech Pro").streams(false)), old_whisper = "lmgg" + std::string(1'050'000, 'x');
    l.put(l.hex("fluid-speech-pro-base-Q8_0.gguf"), fluid);
    l.put(l.own("fluid-speech-pro-custom-Q8_0.gguf"), fluid);
    l.put(l.hex("cohere-transcribe-2.0-nano-Q8_0.gguf"), padded(Gguf().model("cohere_v2", "Cohere Nano").streams(false), 1'000'000));
    l.put(l.hex("cohere-transcribe-2.0-nano-Q8_0.verified.json"), "{}");
    l.put(l.own("kb-whisper-medium-q5_0.bin"), old_whisper);
    l.put(l.own("tokenizer.bin"), old_whisper);
    l.put(l.own("silero-vad.gguf"), fluid);
    l.put(l.own("small.gguf"), "GGUF");
    l.put(l.own("日本語a"), "no model");
    (void) make_folders(l.own("folder.gguf"));

    Models models(l.settings, l.places);
    CHECK(names_of(models) == std::vector<std::string>{ "Cohere Nano", "KB-Whisper Medium", "Fluid Speech Pro Custom", "Fluid Speech Pro Base" });
    CHECK(models.installed()[0].verified && !models.installed()[1].verified && models.installed()[1].family == ModelFamily::whisper);
    // The first choice is a Parakeet model.
    CHECK_EQ(models.selected()->name, "Fluid Speech Pro Custom");

    int  changes = 0;
    auto s       = models.changed.connect([&] { ++changes; });
    models.select(*models.find("nano"));
    CHECK(changes == 1 && models.selected()->name == "Cohere Nano" && l.settings->model_path == l.hex("cohere-transcribe-2.0-nano-Q8_0.gguf"));
    models.refresh();
    CHECK_EQ(changes, 1);

    CHECK_EQ(models.find(" whisper ")->name, "KB-Whisper Medium");
    CHECK_EQ(models.find("PARAKEET")->name, "Fluid Speech Pro Custom");
    CHECK_EQ(models.find("fluid-speech-pro-base-q8_0.gguf")->name, "Fluid Speech Pro Base");
    CHECK_EQ(models.find(l.hex("fluid-speech-pro-base-Q8_0.gguf"))->name, "Fluid Speech Pro Base");
    CHECK(!models.find("qwen") && !models.find("  "));

    // Live words need a Parakeet model that streams and knows the language.
    CHECK(!models.draft("auto"));
    l.put(l.own("parakeet-unified-en-0.6b-Q8_0.gguf"), padded(Gguf().model("parakeet", "Stream").streams(true), 1'200'000));
    models.refresh();
    CHECK(changes == 2 && models.draft("auto") && models.draft("") && models.draft("en-US") && !models.draft("de") && !models.draft("eng"));
    l.put(l.own("z-parakeet-multi.gguf"), padded(Gguf().model("parakeet", "Many").streams(true), 1'300'000));
    models.refresh();
    CHECK_EQ(models.draft("de")->name, "Many");
    models.select(*models.find("Stream"));
    CHECK(!models.draft("auto"));  // This model shows the live words itself.

    // A file that the user selected in another folder, and a link.
    (void) make_folders(l.dir / "other");
    l.put(l.dir / "other/my.model", padded(Gguf().model("whisper", "Mine")));
    CHECK(::symlink((l.dir / "other/my.model").c_str(), l.own("linked.gguf").c_str()) == 0);
    (void) l.settings.update([&](Settings & x) { x.model_path = l.dir / "other/my.model"; });
    CHECK(models.selected()->family == ModelFamily::whisper && models.selected()->path == l.dir / "other/my.model");
    CHECK_EQ(std::ranges::count(models.installed(), 1'100'000u, &Model::bytes), 4);
    // The selected file is not there any more.
    CHECK(remove_file(l.dir / "other/my.model"));
    models.refresh();
    CHECK_EQ(models.selected()->name, "Fluid Speech Pro Custom");

    (void) make_folders(l.hex("cleanup-v3"));
    CHECK(models.cleanup_folder().empty());
    l.put(l.hex("cleanup-v3/runtime.json"), "{}");
    CHECK_EQ(models.cleanup_folder(), l.hex("cleanup-v3"));
    (void) make_folders(l.own("cleanup-v3"));
    l.put(l.own("cleanup-v3/runtime.json"), "{}");
    CHECK_EQ(models.cleanup_folder(), l.own("cleanup-v3"));
}

TEST("only a download of Cex that nobody uses goes to the Trash") {
    Library                  l;
    const std::string        data = padded(Gguf().model("", "")), parakeet = "parakeet-unified-en-0.6b-Q8_0.gguf", qwen = "Qwen3-ASR-1.7B-Q8_0.gguf", cohere = "cohere-transcribe-2.0-Q8_0.gguf";
    std::vector<std::string> trashed;
    const auto               trash = [&](const std::string & path) -> Result<> { return trashed.push_back(path), remove_tree(path); };
    for (const auto & path : { l.own(parakeet), l.own(qwen), l.own("my-model.gguf"), l.hex(cohere), l.hex("orukeet-Q8_0.gguf") }) l.put(path, data);
    CHECK(::symlink(l.hex("orukeet-Q8_0.gguf").c_str(), l.own("orukeet-Q8_0.gguf").c_str()) == 0);

    Models     models(l.settings, l.places);
    const auto all = [&] {
        std::string out;
        for (const Model & m : models.installed())
            if (models.can_remove(m)) out += m.path + "|";
        return out;
    };
    models.select(*models.find(l.own(parakeet)));
    // The selected model, a file of the user, the models of Hex, and a link stay.
    CHECK_EQ(all(), l.own(qwen) + "|");
    for (const Model & m : std::vector(models.installed()))
        if (m.path != l.own(qwen)) CHECK(!models.remove(m, trash));
    // The user can select a model of Hex too. Then the one of Cex is free.
    models.select(*models.find(l.hex(cohere)));
    CHECK(models.selected()->file == cohere && all().contains(l.own(parakeet)) && !all().contains("hex/"));
    models.select(*models.find(l.own(parakeet)));

    int  changes = 0;
    auto s       = models.changed.connect([&] { ++changes; });
    CHECK(!models.remove(*models.find("qwen"), [](const std::string &) -> Result<> { return fail("no Trash"); }) && changes == 0 && file_exists(l.own(qwen)));
    // Another program put a link there after the last look at the folder.
    CHECK(remove_file(l.own(qwen)) && ::symlink(l.hex(cohere).c_str(), l.own(qwen).c_str()) == 0);
    CHECK(!models.remove(*models.find("qwen"), trash) && trashed.empty());
    CHECK(remove_file(l.own(qwen)));
    l.put(l.own(qwen), data);
    CHECK(models.remove(*models.find("qwen"), trash) && trashed == std::vector{ l.own(qwen) } && !models.find("qwen") && changes == 1);

    // The folder itself is a link, for example to the models of Hex.
    CHECK(remove_tree(l.places.own) && ::symlink(l.places.hex.c_str(), l.places.own.c_str()) == 0);
    models.refresh();
    models.select(*models.find(l.own(cohere)));
    CHECK(models.installed().size() == 4 && all().empty());
}

TEST("two formats of one model have the names of their files") {
    Library           l;
    const std::string fluid = padded(Gguf().model("parakeet", "Fluid Speech Pro"));
    l.put(l.own("fluid-speech-pro-Q8_0.gguf"), fluid);
    l.put(l.own("fluid-speech-pro-F16.gguf"), fluid + "larger");
    CHECK(names_of(Models(l.settings, l.places)) == std::vector<std::string>{ "fluid-speech-pro-Q8_0", "fluid-speech-pro-F16" });
}

TEST("downloads a model") {
    Shop         s;
    std::string  agent;
    const Server server([&](const Server::Request & r) {
        agent = r.text;
        if (r.path == "/start") return Server::Reply{ .status = "302 Found", .headers = "Location: /tiny\r\n", .body = "" };
        return Server::file(s.data, r);
    });
    s.open(server.url("/start"));
    s.models->download("nothing");
    CHECK(!s.models->current());
    s.models->download("tiny");
    s.models->download("tiny");  // One at a time.
    CHECK(s.models->current() && s.models->current()->total == s.data.size() && progress_label(*s.models->current()) == "Downloading 0%");
    CHECK_EQ(s.get(), "");
    CHECK(s.file() == s.data && s.part() == -1 && s.ready == std::vector<std::string>{ "tiny" });
    CHECK(s.models->installed().size() == 1 && s.models->installed()[0].verified);
    CHECK(s.phases.front() == Download::Phase::running && server.requests == 2);
    CHECK(agent.contains("User-Agent: cex/"));

    // The receipt has the form of Hex.
    struct stat st{};
    ::stat(s.own("tiny.gguf").c_str(), &st);
    CHECK_EQ(read_file(s.own("tiny.gguf.verified.json")).value_or(""),
             std::format(R"({{"bytes":3000000,"sha256":"{}","modified_ns":{}}})", s.sum, st.st_mtimespec.tv_sec * 1'000'000'000 + st.st_mtimespec.tv_nsec));
    // With the receipt, or with the right content, no second download starts.
    CHECK(s.get().empty() && server.requests == 2);
    CHECK(remove_file(s.own("tiny.gguf.verified.json")));
    CHECK(s.get().empty() && server.requests == 2 && s.file() == s.data && file_exists(s.own("tiny.gguf.verified.json")));
}

TEST("continues a download") {
    Shop                s;
    int                 drops = 0;
    size_t              send  = 700'000;
    std::vector<size_t> from;
    enum { whole, refuse, forget, wrong } mode = whole;
    const Server server([&](const Server::Request & r) {
        from.push_back(r.from);
        auto reply = Server::file(s.data, r);
        if (drops > 0) --drops, reply.send = send;
        if (r.from && mode == refuse) reply = { .status = "416 Range Not Satisfiable", .headers = "", .body = "" };
        if (r.from && mode == forget) reply = { .status = "200 OK", .headers = "", .body = s.data };
        if (r.from && mode == wrong) reply.headers = "Content-Range: bytes 5-2999999/3000000\r\n";
        return reply;
    });
    const auto part = [&](size_t n) { return Library::put(s.own("tiny.gguf.partial"), s.data.substr(0, n)); };
    const auto again = [&] { return remove_file(s.own("tiny.gguf")), remove_file(s.own("tiny.gguf.verified.json")), from.clear(); };

    // The connection breaks three times.
    drops = 3;
    s.open(server.url("/tiny"));
    CHECK_EQ(s.get(), "");
    CHECK(s.file() == s.data && from.size() == 4 && from[0] == 0 && std::ranges::is_sorted(from) && from[3] > 0);
    // It breaks four times before the first new byte: the third time is an error, and then the user tries again.
    again(), part(1000);
    drops = 4, send = 0;
    CHECK(!s.get().empty() && s.part() == 1000 && drops == 1);
    CHECK(s.get().empty() && s.file() == s.data && from == std::vector<size_t>(5, 1000));

    again(), part(1'234'567);
    CHECK(s.get().empty() && s.file() == s.data && from == std::vector<size_t>{ 1'234'567 });
    // A complete part needs no server.
    again(), part(3'000'000);
    CHECK(s.get().empty() && s.file() == s.data && from.empty());
    // A part that is too long.
    again(), Library::put(s.own("tiny.gguf.partial"), s.data + "more");
    CHECK(s.get().empty() && s.file() == s.data && from == std::vector<size_t>{ 0 });
    // Servers that cannot continue.
    for (const auto m : { refuse, wrong }) {
        mode = m;
        again(), part(1000);
        CHECK(s.get().empty() && s.file() == s.data && from == (std::vector<size_t>{ 1000, 0 }));
    }
    mode = forget;
    again(), part(1000);
    CHECK(s.get().empty() && s.file() == s.data && from == std::vector<size_t>{ 1000 });
    // The link must not lead the download to another file.
    mode = whole;
    again();
    Library::put(s.dir / "victim", "keep");
    CHECK(::symlink((s.dir / "victim").c_str(), s.own("tiny.gguf.partial").c_str()) == 0);
    CHECK(s.get().empty() && s.file() == s.data && read_file(s.dir / "victim").value_or("") == "keep");
}

TEST("refuses a wrong file") {
    Shop         s;
    const Server server([&](const Server::Request & r) {
        if (r.path == "/missing") return Server::Reply{ .status = "404 Not Found", .headers = "", .body = "no" };
        if (r.path == "/short") return Server::Reply{ .status = "200 OK", .headers = "", .body = "<html>Please log in</html>" };
        if (r.path == "/away") return Server::Reply{ .status = "302 Found", .headers = "Location: http://example.invalid/tiny\r\n", .body = "" };
        if (r.path == "/file") return Server::Reply{ .status = "302 Found", .headers = "Location: file:///etc/hosts\r\n", .body = "" };
        return Server::file(s.data, r);
    });
    const auto error = [&](std::string_view path) { return s.open(server.url(path)), s.get(); };
    CHECK_EQ(error("/missing"), "Download failed (HTTP 404)");
    CHECK_EQ(error("/short"), "Size mismatch (got 26, expected 3000000)");
    CHECK_EQ(error("/away"), "Refused redirect to non-HTTPS URL");
    CHECK(!error("/file").empty());  // macOS refuses this itself.
    for (const auto url : { "http://example.invalid/x", "ftp://127.0.0.1/x", "https://user:word@example.invalid/x", "file:///etc/hosts", "", "https://" }) {
        s.open(url);
        CHECK_EQ(s.get(), "Invalid download URL");
    }
    CHECK(s.models->current()->phase == Download::Phase::failed && s.models->current()->id == "tiny" && s.ready.empty());

    s.places.offers[0].bytes = 1ull << 60;
    s.places.offers[0].url   = "https://example.invalid/huge";  // No request goes out.
    s.models                 = std::make_unique<Models>(s.settings, s.places);
    CHECK_EQ(s.get(), "Not enough disk space");

    s.open(server.url("/tiny"), std::string(64, '0'));
    CHECK_EQ(s.get(), "Checksum mismatch — please retry");
    CHECK(s.part() == -1 && s.file().empty() && s.models->installed().empty());
    // The folder is a file.
    s.places.own = s.dir / "settings.json";
    Library::put(s.places.own, "{}");
    s.open(server.url("/tiny"));
    CHECK_EQ(s.get(), "Could not create models folder");
}

TEST("a cancel keeps the part that is here") {
    Shop         s;
    const Server server([&](const Server::Request & r) {
        auto reply    = Server::file(s.data, r);
        reply.slow_ms = r.from ? 0 : 10;
        return reply;
    });
    s.open(server.url("/tiny"));
    s.models->download("tiny");
    CHECK(run_until([&] { return s.models->current()->done > 500'000; }, 20));
    s.models->cancel_download();
    CHECK(!s.models->current() && s.ready.empty());
    s.models->cancel_download();
    CHECK(run_until([&] { return s.part() > 500'000; }));
    CHECK(s.get().empty() && s.file() == s.data && server.requests == 2);

    // The app ends during a download.
    remove_file(s.own("tiny.gguf"));
    s.open(server.url("/tiny"));
    s.models->download("tiny");
    CHECK(run_until([&] { return s.models->current()->done > 100'000; }, 20));
    s.a = {}, s.b = {}, s.models.reset();
    CHECK(run_until([&] { return s.part() > 100'000; }));
}

TEST("waits for another program that downloads") {
    Shop         s;
    const Server server([&](const Server::Request & r) { return Server::file(s.data, r); });
    s.open(server.url("/tiny"));
    Fd other(::open(s.own(".download.lock").c_str(), O_CREAT | O_RDWR | O_CLOEXEC, 0600));
    CHECK(::flock(other.fd, LOCK_EX) == 0);
    s.models->download("tiny");
    CHECK(run_until([&] { return s.models->current()->phase == Download::Phase::waiting; }));
    CHECK(progress_label(*s.models->current()) == "Waiting…" && server.requests == 0);
    other = Fd();
    CHECK(run_until([&] { return !s.models->current(); }) && s.file() == s.data);
}

TEST("unpacks the clean-up model") {
    Shop       s;
    const auto pack = [&](std::string_view folder, auto && fill) {
        const std::string from = s.dir / "pack", zip = s.dir / "x.zip", root = from + "/" + std::string(folder);
        (void) remove_tree(from);
        (void) make_folders(root);
        fill(root);
        CHECK(std::system(std::format("/usr/bin/ditto -c -k {} {}", from, zip).c_str()) == 0);
        return read_file(zip).value_or("");
    };
    const auto good = [&](std::string_view version) {
        return [&s, version](const std::string & root) {
            for (const auto name : { "runtime.json", "tokenizer.json" }) s.put(root + "/" + name, version);
            (void) make_folders(root + "/tagger.mlmodelc/weights");
            s.put(root + "/tagger.mlmodelc/weights/weight.bin", version);
        };
    };
    std::string  zip, sum;
    const Server server([&](const Server::Request & r) { return Server::file(zip, r); });
    const auto   get = [&](std::string data) {
        zip = std::move(data), sum = sha256(zip);
        s.open(server.url("/x"));
        s.a = {}, s.b = {}, s.models.reset();
        s.places.offers = { { .id = "tiny", .name = "Smart Cleanup", .file = "x.zip", .url = s.urls[s.urls.size() - 2], .sha256 = sum, .bytes = zip.size() } };
        s.models        = std::make_unique<Models>(s.settings, s.places);
        return s.get();
    };
    const auto installed = [&] { return read_file(s.own("cleanup-v3/tagger.mlmodelc/weights/weight.bin")).value_or(""); };

    CHECK_EQ(get(pack("cleanup-v3", good("one"))), "");
    CHECK(installed() == "one" && read_file(s.own("cleanup-v3/.pin")).value_or("") == sum && s.models->cleanup_folder() == s.own("cleanup-v3"));
    CHECK(!file_exists(s.own("x.zip.partial")) && !file_exists(s.own("x.zip")) && !file_exists(s.own(".cleanup-v3.unpacking")));
    // The same version again needs no server. A new version replaces the old one.
    const int before = server.requests;
    CHECK(s.get().empty() && server.requests == before);
    CHECK_EQ(get(pack("cleanup-v3", good("two"))), "");
    CHECK_EQ(installed(), "two");

    // A bad archive changes nothing.
    CHECK_EQ(get(noise(5000)), "Could not unpack cleanup archive");
    CHECK_EQ(get(pack("other", good("x"))), "Unexpected cleanup archive layout");
    CHECK_EQ(get(pack("cleanup-v3", [&](const std::string & root) { s.put(root + "/runtime.json", "{}"); })), "Cleanup archive missing required files");
    CHECK_EQ(get(pack("cleanup-v3", [&](const std::string & root) {
        good("x")(root);
        CHECK(::symlink("/etc/hosts", (root + "/link").c_str()) == 0);
    })), "Cleanup archive failed safety check");
    CHECK_EQ(get(pack("cleanup-v3", [&](const std::string & root) {
        good("x")(root);
        for (int i = 0; i < 70; ++i) s.put(std::format("{}/{}", root, i), "x");
    })), "Cleanup archive failed safety check");
    CHECK_EQ(installed(), "two");
    CHECK(!file_exists(s.own(".cleanup-v3.unpacking")) && !file_exists(s.own("x.zip.partial")));
}

}  // namespace cex
