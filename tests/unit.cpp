// Unit tests that need no model. Each fast kernel is compared with a slow, direct version of the same formula.
#include "../src/engine/audio_file.hpp"
#include "../src/engine/mel.hpp"
#include "../src/engine/q8.hpp"
#include "../src/engine/spin_team.hpp"
#include "../src/history.hpp"
#include "../src/json.hpp"

#include <sys/stat.h>
#include <unistd.h>

#include <complex>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <numbers>
#include <print>
#include <random>
#include <set>

static int checks = 0, failures = 0;
#define CHECK(cond, ...) (++checks, (cond) ? void() : ++failures > 20 ? void() : (std::print("FAIL {}:{} {} ", __FILE__, __LINE__, #cond), std::println("" __VA_ARGS__)))

using namespace cex;

static std::mt19937 rng(7);
static float        uniform(float lo, float hi) { return std::uniform_real_distribution<float>(lo, hi)(rng); }

static void test_math() {
    double e = 0, s = 0, t = 0;
    for (float x = -20; x < 20; x += 0.00037f) {
        const float32x4_t v = vdupq_n_f32(x);
        e = std::max(e, std::abs(vgetq_lane_f32(exp4(v), 0) / std::exp(double(x)) - 1));
        s = std::max(s, std::abs(vgetq_lane_f32(sigmoid4(v), 0) - 1 / (1 + std::exp(-double(x)))));
        t = std::max(t, std::abs(vgetq_lane_f32(tanh4(v), 0) - std::tanh(double(x))));
    }
    CHECK(e < 3e-7, "exp4 relative error {}", e);
    CHECK(s < 2e-7, "sigmoid4 error {}", s);
    CHECK(t < 3e-7, "tanh4 error {}", t);
    for (const float x : { -1e9f, -200.0f, -88.0f, 88.0f, 200.0f, 1e9f }) {
        CHECK(std::abs(vgetq_lane_f32(sigmoid4(vdupq_n_f32(x)), 0) - (x > 0 ? 1.0f : 0.0f)) < 1e-6f, "sigmoid4({})", x);
        CHECK(std::abs(vgetq_lane_f32(tanh4(vdupq_n_f32(x)), 0) - (x > 0 ? 1.0f : -1.0f)) < 1e-6f, "tanh4({})", x);
    }
}

static void test_q8() {
    for (const auto [rows, cols] : { std::pair{ 1025, 640 }, { 2560, 640 }, { 4, 32 }, { 7, 64 }, { 13, 96 } }) {
        const int            blocks = cols / 32;
        std::vector<uint8_t> file(static_cast<size_t>(rows) * blocks * 34);
        for (size_t at = 0; at < file.size(); at += 34) {
            const __fp16 scale = static_cast<__fp16>(uniform(1e-4f, 2e-2f));
            std::memcpy(&file[at], &scale, 2);
            for (int k = 0; k < 32; ++k) file[at + 2 + k] = static_cast<uint8_t>(static_cast<int8_t>(static_cast<int>(rng() % 255) - 127));
        }
        std::vector<float> x(cols);
        for (auto & v : x) v = uniform(-3, 3);
        std::vector<int8_t> q(cols);
        const float         xs = quantize(x.data(), q.data(), cols);
        float               peak = 0;
        for (const float v : x) peak = std::max(peak, std::abs(v));
        CHECK(std::abs(xs - peak / 127) < 1e-9f);
        for (int i = 0; i < cols; ++i) CHECK(std::abs(q[i] * xs - x[i]) <= xs * 0.5001f, "{} {}", q[i] * xs, x[i]);

        const Q8Matrix     m(file.data(), rows, cols);
        std::vector<float> y(m.groups * 4, 0.25f);
        const int          half = m.groups / 2;  // Two ranges, as the thread team does.
        accumulate(m, q.data(), xs, 0, half, y.data());
        accumulate(m, q.data(), xs, half, m.groups, y.data());
        double worst = 0;
        for (int r = 0; r < rows; ++r) {
            double sum = 0.25, size = 0.25;
            for (int b = 0; b < blocks; ++b) {
                const uint8_t * p = &file[(static_cast<size_t>(r) * blocks + b) * 34];
                __fp16          scale;
                std::memcpy(&scale, p, 2);
                for (int k = 0; k < 32; ++k) {
                    const double term = double(scale) * static_cast<int8_t>(p[2 + k]) * q[b * 32 + k] * double(xs);
                    sum += term;
                    size += std::abs(term);
                }
            }
            worst = std::max(worst, std::abs(y[r] - sum) / size);
        }
        CHECK(worst < 1e-6, "{}x{}: {}", rows, cols, worst);
        for (int r = rows; r < m.groups * 4; ++r) CHECK(y[r] == 0.25f, "padding row {}", r);
    }
    std::vector<float>  zero(32, 0.0f), bad(32, std::numeric_limits<float>::infinity());
    std::vector<int8_t> q(32, 5);
    CHECK(quantize(zero.data(), q.data(), 32) == 0 && q[0] == 0);
    CHECK(quantize(bad.data(), q.data(), 32) == 0 && q[31] == 0);
}

static void test_team() {
    SpinTeam team(3);
    for (int round = 0; round < 200; ++round) {
        const SpinTeam::Session awake(team);
        for (uint32_t chunks : { 1u, 4u, 8u, 33u }) {
            std::vector<uint32_t> hits(chunks, 0);  // Plain integers: a chunk that runs twice, or late, is a data race.
            team.run(chunks, [&](uint32_t i) { hits[i] += i + 1; });
            for (uint32_t i = 0; i < chunks; ++i) CHECK(hits[i] == i + 1, "chunk {} of {}: {}", i, chunks, hits[i]);
        }
    }
    for (int i = 0; i < 10000; ++i) {  // Start and stop at different moments. A lost wake-up hangs here.
        SpinTeam idle(3);
        for (int spin = i % 40; spin-- > 0;) __asm__ volatile("isb");
        if (i % 3 == 0) const SpinTeam::Session awake(idle);
    }
    uint32_t sum = 0;  // Without a session the caller does all the work.
    team.run(10, [&](uint32_t i) { std::atomic_ref(sum) += i; });
    CHECK(sum == 45);
}

// The NeMo formula in double precision with a direct DFT.
static std::vector<double> slow_mel(const std::vector<float> & pcm, int bands) {
    const int           n = static_cast<int>(pcm.size()), frames = n / 160 + 1;
    std::vector<double> x(n + 512), out(static_cast<size_t>(frames) * bands);
    for (int i = 0; i < n; ++i) x[256 + i] = i ? pcm[i] - 0.97 * pcm[i - 1] : pcm[0];
    for (int i = 0; i < 256; ++i) x[i] = x[512 - i], x[256 + n + i] = x[256 + n - 2 - i];
    const auto hz = [&](double m) {
        const double mel = m * (15 + std::log(8.0) / (std::log(6.4) / 27)) / (bands + 1);
        return mel < 15 ? mel * 200 / 3 : 1000 * std::exp((mel - 15) * std::log(6.4) / 27);
    };
    std::vector<std::complex<double>> turn(512);
    for (int i = 0; i < 512; ++i) turn[i] = std::polar(1.0, -2 * std::numbers::pi * i / 512);
    for (int t = 0; t < frames; ++t) {
        double power[257];
        for (int k = 0; k <= 256; ++k) {
            std::complex<double> sum = 0;
            for (int i = 0; i < 400; ++i)
                sum += x[t * 160 + 56 + i] * (0.5 - 0.5 * std::cos(2 * std::numbers::pi * i / 399)) * turn[k * (56 + i) % 512];
            power[k] = std::norm(sum);
        }
        for (int m = 0; m < bands; ++m) {
            double sum = 0;
            for (int k = 0; k <= 256; ++k) {
                const double f = k * 31.25;
                sum += power[k] * std::max(0.0, std::min((f - hz(m)) / (hz(m + 1) - hz(m)), (hz(m + 2) - f) / (hz(m + 2) - hz(m + 1)))) * 2 / (hz(m + 2) - hz(m));
            }
            out[static_cast<size_t>(m) * frames + t] = std::log(sum + 0x1p-24);
        }
    }
    for (int m = 0; m < bands; ++m) {
        double * r = &out[static_cast<size_t>(m) * frames], mean = 0, var = 0;
        for (int t = 0; t < frames; ++t) mean += r[t] / frames;
        for (int t = 0; t < frames; ++t) var += (r[t] - mean) * (r[t] - mean) / (frames - 1);
        for (int t = 0; t < frames; ++t) r[t] = (r[t] - mean) / (std::sqrt(var) + 1e-5);
    }
    return out;
}

static void test_mel() {
    const MelFrontend mel(128);
    for (const int n : { 257, 1600, 16000, 16001, 20159 }) {
        std::vector<float> pcm(n);
        for (int i = 0; i < n; ++i)
            pcm[i] = 0.3f * std::sin(0.05f * i) * std::sin(0.0007f * i) + 0.1f * std::sin(0.9f * i) + uniform(-0.02f, 0.02f);
        const auto         want = slow_mel(pcm, 128);
        std::vector<float> got(want.size());
        CHECK(mel.compute(pcm, got));
        double worst = 0;
        for (size_t i = 0; i < want.size(); ++i) worst = std::max(worst, std::abs(got[i] - want[i]));
        CHECK(worst < 2e-3, "n={} worst error {}", n, worst);
    }
    std::vector<float> out(128 * 4);
    CHECK(!mel.compute(std::vector<float>(256), out));    // Too short to reflect.
    CHECK(!mel.compute(std::vector<float>(1600), out));   // Output too small.
    std::vector<float> silent(128 * 11);
    CHECK(mel.compute(std::vector<float>(1600), silent));
    for (const float v : silent) CHECK(std::isfinite(v) && std::abs(v) < 1e-3f, "{}", v);
}

static void test_json() {
    const auto ok = [](std::string_view s) { return json::Parser(s).parse().has_value(); };
    for (const char * s : { "{}", "[]", " [1, -2.5e3, true, false, null] ", R"({"a":{"b":["c"]}})", "\"\"", "0" }) CHECK(ok(s), "{}", s);
    for (const char * s : { "", "{", "[1,]", "{\"a\"}", "{\"a\":}", "[1 2]", "\"abc", R"("\x")", R"("\ud800")", R"("\udc00")", "tru", "+1", ".5",
                            "1x", "[]]", "nul", R"("\u12)", R"({"a":1,})" }) CHECK(!ok(s), "{}", s);
    CHECK(!ok(std::string(200, '[') + std::string(200, ']')));
    const auto v = json::Parser(R"({"t":"a\"\\\/\n\t\u00e9\ud83d\ude00","n":1766900000123,"big":1e300,"s":"x"})").parse();
    CHECK(v && v->str("t") == "a\"\\/\n\t\u00e9\U0001F600");
    CHECK(v && v->num("n") == 1766900000123 && v->num("big") == 0 && v->num("s") == 0 && v->num("none") == 0 && v->str("n").empty());
    const std::string odd = "q\" b\\ nl\n tab\t nul\x01 \u00e9";
    const auto        back = json::Parser(json::quote(odd)).parse();
    CHECK(back && std::get<std::string>(back->v) == odd);
}

static std::vector<std::string> find(const std::string & path, std::string_view q, size_t limit = 25) {
    std::vector<std::string> out;
    const auto               h = History::open(path);
    CHECK(h.has_value(), "{}", h ? "" : h.error());
    if (h) h->search(q, limit, [&](const EntryView & e) { out.emplace_back(e.text); });
    return out;
}
static std::string slurp(const std::string & p) {
    std::ifstream f(p, std::ios::binary);
    return { std::istreambuf_iterator<char>(f), {} };
}
static void spit(const std::string & p, std::string_view s) { std::ofstream(p, std::ios::binary | std::ios::trunc).write(s.data(), static_cast<std::streamsize>(s.size())); }

static void test_history(const std::string & dir) {
    using V = std::vector<std::string>;
    CHECK(fold("Hello, WORLD-wide 42!") == " hello world wide 42 ");
    CHECK(fold("Caf\u00e9 \u00dcBER na\u00efve") == " cafe uber naive ", "{}", fold("Caf\u00e9 \u00dcBER na\u00efve"));
    CHECK(fold("") == "" && fold(" .,! ") == "");
    CHECK(fold("\xff\xfe" "abc") == " abc ");  // Not valid UTF-8.
    CHECK(count_words("  a  b\tc\n") == 3 && count_words("") == 0 && count_words(" ") == 0);

    const std::string p = dir + "/h.cexlog";
    CHECK(find(p, "x").empty());  // No file yet.
    const auto add = [&](std::vector<Entry> e) { return History::append(p, e).has_value(); };
    CHECK(add({ { .text = "Fix the cache key", .app = "Zed" }, { .text = "Keyboard cached \u00e9t\u00e9", .app = "Mail" } }));
    CHECK(add({ { .text = "Ship it", .app = "Cache App" } }));
    CHECK((find(p, "") == V{ "Ship it", "Keyboard cached \u00e9t\u00e9", "Fix the cache key" }));  // Newest first.
    CHECK((find(p, "cache key") == V{ "Keyboard cached \u00e9t\u00e9", "Fix the cache key" }));    // Prefixes, any order.
    CHECK((find(p, "CACHE") == V{ "Ship it", "Keyboard cached \u00e9t\u00e9", "Fix the cache key" }));  // Also the app name.
    CHECK((find(p, "cache", 1) == V{ "Ship it" }));
    CHECK((find(p, "ete") == V{ "Keyboard cached \u00e9t\u00e9" }) && (find(p, "\u00c9T\u00c9") == V{ "Keyboard cached \u00e9t\u00e9" }));
    CHECK((find(p, "it ca") == V{ "Ship it" }));
    CHECK(find(p, "ey").empty() && find(p, "zzyzx").empty() && find(p, "keys").empty());
    CHECK(find(p, "cache-key") == find(p, "cache key"));
    {
        const auto h = History::open(p);
        CHECK(h && h->totals().entries == 3 && h->totals().words == 0);
        V ids;
        h->search("", 9, [&](const EntryView & e) { ids.push_back(std::to_string(e.id)); });
        CHECK((ids == V{ "3", "2", "1" }));
    }

    // Search against a direct implementation, on random words with shared prefixes.
    const std::string r = dir + "/r.cexlog";
    const V           words{ "a", "ab", "abc", "abcdefghijklmnopqrstuv", "b", "ba", "key", "keyboard", "keys", "cache", "cached", "7", "77" };
    const auto        pick = [&] { return words[rng() % words.size()]; };
    std::vector<Entry> all;
    for (int i = 0; i < 3000; ++i) {
        Entry e{ .app = pick() };
        for (unsigned n = rng() % 12; n-- > 0;) e.text += pick() + (rng() % 3 ? " " : ", ");
        all.push_back(e);
    }
    CHECK(History::append(r, all).has_value());
    for (int i = 0; i < 400; ++i) {
        V q;
        for (unsigned n = 1 + rng() % 3; n-- > 0;) { q.push_back(pick()); q.back().resize(1 + rng() % q.back().size()); }
        std::string joined;
        for (const auto & w : q) joined += w + " ";
        V want;
        for (size_t k = all.size(); k-- > 0 && want.size() < 25;) {
            const auto starts = [&](const std::string & w) { return (" " + all[k].text + " " + all[k].app).contains(" " + w); };
            if (std::ranges::all_of(q, starts)) want.push_back(all[k].text);
        }
        CHECK(find(r, joined) == want, "query '{}'", joined);
    }

    // Damage. No change to the file may cause a crash or an endless loop (the sanitizers watch the reads).
    const std::string good = slurp(p), d = dir + "/d.cexlog";
    for (size_t n = 0; n <= good.size(); ++n) {  // Every truncation.
        spit(d, std::string_view(good).substr(0, n));
        if (const auto h = History::open(d)) h->search("cache", 25, [](const EntryView &) {});
        else CHECK(n < good.size() && !h.error().empty());
    }
    for (int i = 0; i < 4000; ++i) {
        std::string bad = good;
        for (unsigned k = 1 + rng() % 3; k-- > 0;) bad[rng() % bad.size()] = static_cast<char>(rng());
        spit(d, bad);
        size_t n = 0;
        if (const auto h = History::open(d)) h->search("", 1000, [&](const EntryView & e) { n += e.text.size() + e.raw.size() + e.app.size(); });
        CHECK(n <= bad.size() * 4);
    }
    spit(d, "");  // A crash directly after the file was made.
    CHECK(find(d, "x").empty());
    CHECK(History::append(d, { { .text = "after a crash" } }).has_value() && find(d, "crash").size() == 1);
    spit(d, good + "partial record from a crash");  // The header does not include the tail, so the next append replaces it.
    CHECK(find(d, "").size() == 3 && History::append(d, { { .text = "next" } }).has_value() && find(d, "").size() == 4);
    spit(d, "this is some other file, and it is longer than the header of 64 bytes ......");
    const std::string before = slurp(d);
    CHECK(!History::open(d) && !History::append(d, { { .text = "x" } }) && slurp(d) == before);  // Do not overwrite it.
    CHECK(!History::open(dir) && !History::append(dir + "/none/h", { {} }));

    // Two processes append at the same time.
    const std::string c = dir + "/c.cexlog";
    for (int k = 0; k < 4; ++k)
        if (::fork() == 0) {
            for (int i = 0; i < 25; ++i) if (!History::append(c, { { .text = std::format("p{} n{}", k, i) } })) ::_exit(1);
            ::_exit(0);
        }
    for (int k = 0, status = 0; k < 4; ++k) CHECK(::wait(&status) > 0 && status == 0);
    const auto found = find(c, "", 1000);
    CHECK(std::set(found.begin(), found.end()).size() == 100, "{}", found.size());
}

static void test_audio(const std::string & dir) {
    const auto u32 = [](uint32_t v) { return std::string(reinterpret_cast<const char *>(&v), 4); };
    const auto u16 = [](uint16_t v) { return std::string(reinterpret_cast<const char *>(&v), 2); };
    const auto wav = [&](uint32_t rate, uint16_t channels, const std::string & extra, const std::string & data, uint32_t claimed) {
        const std::string fmt = "fmt " + u32(16) + u16(1) + u16(channels) + u32(rate) + u32(rate * channels * 2) + u16(static_cast<uint16_t>(channels * 2)) + u16(16);
        const std::string body = "WAVE" + fmt + extra + "data" + u32(claimed) + data;
        return "RIFF" + u32(static_cast<uint32_t>(body.size())) + body;
    };
    std::string pcm;
    for (int i = 0; i < 16000; ++i) pcm += u16(static_cast<uint16_t>(static_cast<int16_t>(12000 * std::sin(i * 0.1))));
    const std::string p = dir + "/a.wav";
    const auto        n = static_cast<uint32_t>(pcm.size());
    spit(p, wav(16000, 1, "", pcm, n));
    const auto a = read_audio(p.c_str());
    CHECK(a && a->size() == 16000 && std::abs((*a)[100] - std::sin(10.0) * 12000 / 32768) < 1e-4);
    spit(p, wav(16000, 1, "LIST" + u32(3) + "abc" + std::string(1, '\0'), pcm, n));  // A chunk with an odd size.
    CHECK(read_audio(p.c_str()) == a);
    spit(p, wav(16000, 1, "", pcm, 0xFFFFFFFF));  // A recorder that did not write the final size.
    CHECK(read_audio(p.c_str()) == a);
    spit(p, wav(32000, 1, "", pcm, n));  // Another rate goes through AudioToolbox.
    const auto b = read_audio(p.c_str());
    CHECK(b && std::abs(static_cast<int>(b->size()) - 8000) < 40, "{}", b ? b->size() : 0);
    spit(p, wav(16000, 2, "", pcm, n));
    const auto s = read_audio(p.c_str());
    CHECK(s && s->size() == 8000, "{}", s ? s->size() : 0);
    CHECK(!read_audio((dir + "/none.wav").c_str()) && !read_audio(dir.c_str()));
    for (const std::string & bad : { std::string(), std::string("RIFF"), std::string("RIFF\0\0\0\0WAVE", 12), std::string(5000, 'x') }) {
        spit(p, bad);
        CHECK(!read_audio(p.c_str()) || read_audio(p.c_str())->empty());
    }
    const std::string good = wav(16000, 1, "", pcm.substr(0, 64), 64);
    for (int i = 0; i < 3000; ++i) {
        std::string x = good.substr(0, 1 + rng() % good.size());
        x[rng() % x.size()] = static_cast<char>(rng());
        if (x.size() < 12 || x.compare(0, 4, "RIFF") || x.compare(8, 4, "WAVE")) continue;
        spit(p, x);
        (void) read_audio(p.c_str());
    }
}

int main() {
    ::alarm(60);  // A test that hangs must fail.
    char dir[] = "/tmp/cex-unit-XXXXXX";
    if (!::mkdtemp(dir)) return 1;
    test_math();
    test_q8();
    test_team();
    test_mel();
    test_json();
    test_history(dir);
    test_audio(dir);
    for (const char * f : { "h", "r", "d", "c" }) ::unlink((std::string(dir) + "/" + f + ".cexlog").c_str());
    ::unlink((std::string(dir) + "/a.wav").c_str());
    ::rmdir(dir);
    std::println("{} checks, {} failures", checks, failures);
    return failures != 0;
}
