#include "check.hpp"
#include "engine/decoder.hpp"
#include "engine/mel.hpp"
#include "engine/q8.hpp"
#include "engine/spin_team.hpp"
#include "ggml.h"
#include "gguf.h"

#include <complex>
#include <numbers>

// Each fast kernel is compared with a slow, direct version of the same formula.
namespace cex {

TEST("exp, sigmoid, and tanh") {
    double e = 0, s = 0, t = 0;
    for (float x = -20; x < 20; x += 0.00037f) {
        const float32x4_t v = vdupq_n_f32(x);
        e = std::max(e, std::abs(vgetq_lane_f32(exp4(v), 0) / std::exp(double(x)) - 1));
        s = std::max(s, std::abs(vgetq_lane_f32(sigmoid4(v), 0) - 1 / (1 + std::exp(-double(x)))));
        t = std::max(t, std::abs(vgetq_lane_f32(tanh4(v), 0) - std::tanh(double(x))));
    }
    CHECK(e < 3e-7);
    CHECK(s < 2e-7);
    CHECK(t < 3e-7);
    for (const float x : { -1e9f, -200.0f, -88.0f, 88.0f, 200.0f, 1e9f }) {
        CHECK(std::abs(vgetq_lane_f32(sigmoid4(vdupq_n_f32(x)), 0) - (x > 0 ? 1.0f : 0.0f)) < 1e-6f);
        CHECK(std::abs(vgetq_lane_f32(tanh4(vdupq_n_f32(x)), 0) - (x > 0 ? 1.0f : -1.0f)) < 1e-6f);
    }
}

TEST("products of Q8_0 matrices") {
    for (const auto [rows, cols] : { std::pair{ 1025, 640 }, { 2560, 640 }, { 4, 32 }, { 7, 64 }, { 13, 96 } }) {
        const int            blocks = cols / 32;
        std::vector<uint8_t> file(static_cast<size_t>(rows) * blocks * 34);
        for (size_t at = 0; at < file.size(); at += 34) {
            const __fp16 scale = static_cast<__fp16>(uniform(1e-4f, 2e-2f));
            std::memcpy(&file[at], &scale, 2);
            for (int k = 0; k < 32; ++k) file[at + 2 + k] = static_cast<uint8_t>(static_cast<int8_t>(static_cast<int>(rng()() % 255) - 127));
        }
        std::vector<float> x(cols);
        for (auto & v : x) v = uniform(-3, 3);
        std::vector<int8_t> q(cols);
        const float         xs = quantize(x.data(), q.data(), cols);
        float               peak = 0;
        for (const float v : x) peak = std::max(peak, std::abs(v));
        CHECK(std::abs(xs - peak / 127) < 1e-9f);
        for (int i = 0; i < cols; ++i) CHECK(std::abs(q[i] * xs - x[i]) <= xs * 0.5001f);

        const Q8Matrix     m(file.data(), rows, cols);
        std::vector<float> y(m.groups * 4, 0.25f);
        const int          half = m.groups / 2;  // Two ranges, as the thread team does.
        accumulate(m, q.data(), xs, 0, half, y.data());
        accumulate(m, q.data(), xs, half, m.groups, y.data());
        double worst = 0;
        int    wrong = 0;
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
                    wrong += m.at(r, b * 32 + k) != scale * static_cast<int8_t>(p[2 + k]);
                }
            }
            worst = std::max(worst, std::abs(y[r] - sum) / size);
        }
        CHECK(worst < 1e-6 && wrong == 0);
        for (int r = rows; r < m.groups * 4; ++r) CHECK(y[r] == 0.25f);
    }
    std::vector<float>  zero(32, 0.0f), bad(32, std::numeric_limits<float>::infinity());
    std::vector<int8_t> q(32, 5);
    CHECK(quantize(zero.data(), q.data(), 32) == 0 && q[0] == 0);
    CHECK(quantize(bad.data(), q.data(), 32) == 0 && q[31] == 0);
}

TEST("the thread team") {
    SpinTeam team(3);
    for (int round = 0; round < 200; ++round) {
        const SpinTeam::Session awake(team);
        for (uint32_t chunks : { 1u, 4u, 8u, 33u }) {
            std::vector<uint32_t> hits(chunks, 0);  // Plain integers: a chunk that runs twice, or late, is a data race.
            team.run(chunks, [&](uint32_t i) { hits[i] += i + 1; });
            for (uint32_t i = 0; i < chunks; ++i) CHECK(hits[i] == i + 1);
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
        const int valid = n / 160;  // The last frame does not count.
        double *  r = &out[static_cast<size_t>(m) * frames], mean = 0, var = 0;
        for (int t = 0; t < valid; ++t) mean += r[t] / valid;
        for (int t = 0; t < valid; ++t) var += (r[t] - mean) * (r[t] - mean) / (valid - 1);
        for (int t = 0; t < frames; ++t) r[t] = (r[t] - mean) / (std::sqrt(var) + 1e-5);
    }
    return out;
}

namespace {
// Writes the decoder of a model with 32 units and 64 words. All weights are zero, so only the biases select the words.
bool write_model(const std::string & path, int units = 32, std::string_view without = {}, int rows_more = 0) {
    const std::unique_ptr<gguf_context, decltype(&gguf_free)> file(gguf_init_empty(), gguf_free);
    const std::unique_ptr<ggml_context, decltype(&ggml_free)> tensors(ggml_init({ .mem_size = 1 << 20, .mem_buffer = nullptr, .no_alloc = false }), ggml_free);
    for (const auto & [key, value] : { std::pair("predictor.hidden", units), { "joint.hidden", 32 }, { "predictor.vocab", 64 }, { "predictor.n_layers", 2 } })
        gguf_set_val_u32(file.get(), std::format("stt.parakeet.{}", key).c_str(), static_cast<uint32_t>(value));
    for (const auto & [name, rows] : { std::pair("pred.lstm.0.Wx", 128), { "pred.lstm.0.Wh", 128 }, { "pred.lstm.1.Wx", 128 }, { "pred.lstm.1.Wh", 128 }, { "joint.pred.weight", 32 }, { "joint.out.weight", 64 + rows_more }, { "pred.embed.weight", 64 } }) {
        if (name == without) continue;
        ggml_tensor * const t = ggml_new_tensor_2d(tensors.get(), GGML_TYPE_Q8_0, 32, rows);
        std::memset(ggml_get_data(t), 0, ggml_nbytes(t));
        gguf_add_tensor(file.get(), ggml_set_name(t, name));
    }
    return gguf_write_to_file(file.get(), path.c_str(), false);
}
}  // namespace

TEST("the decoder refuses a model or a request with wrong sizes") {
    const TempFolder  dir;
    const std::string path = dir / "model.gguf";
    const auto        reads = [&] { return RnntDecoder::from_gguf(path) != nullptr; };
    ggml_log_set([](ggml_log_level, const char *, void *) {}, nullptr);  // It writes a line for each bad file.
    CHECK(!reads() && write_file(path, "GGUF and no model") && !reads());
    CHECK(write_model(path, 33) && !reads() && write_model(path, 1 << 20) && !reads() && write_model(path, 64) && !reads());
    CHECK(write_model(path, 32, "pred.lstm.1.Wh") && !reads() && write_model(path, 32, {}, 1) && !reads());
    CHECK(write_model(path) && reads());
    const std::string whole = *read_file(path);
    for (size_t n = 0; n < whole.size(); n += 97) CHECK(write_file(dir / "short.gguf", std::string_view(whole).substr(0, n)) && !RnntDecoder::from_gguf(dir / "short.gguf"));

    // Word 7 has the best bias, and each frame has at most two words.
    const std::vector<float>  zero(64 * 32), enc(3 * 8);
    std::vector<float>        best(64);
    const float * const       bias[] = { zero.data(), zero.data() };
    best[7] = 1;
    using View = transcribe_parakeet_decoder_weights_view;
    const View good{ .head_kind = 1, .d_enc = 8, .pred_hidden = 32, .pred_n_layers = 2, .pred_vocab = 64, .joint_h = 32, .joint_n = 64, .blank_id = 63, .activation = 0, .tdt_max_symbols = 2, .tdt_global_budget = 0, .n_durations = 0,
                     .tdt_durations = nullptr, .embed_w = nullptr, .lstm_Wx = nullptr, .lstm_Wh = nullptr, .lstm_b = bias, .joint_enc_w = zero.data(), .joint_enc_b = zero.data(), .joint_pred_w = nullptr, .joint_pred_b = zero.data(),
                     .joint_out_w = nullptr, .joint_out_b = best.data() };
    const auto decoder = RnntDecoder::from_gguf(path);
    std::vector<transcribe_parakeet_emitted_token> words(6);
    int        count  = 0;
    const auto decode = [&](const View & w, int frames = 3, int most = 6) { return decoder->decode(w, enc.data(), frames, nullptr, nullptr, nullptr, 10, words.data(), most, &count, nullptr); };
    CHECK(decode(good) == 0 && count == 6 && words[0].id == 7 && words[0].step_at_emit == 10 && words[5].step_at_emit == 12);
    CHECK(decode(good, 0) == -1 && decode(good, 3, 5) == -1);
    const float * const no_bias[] = { zero.data(), nullptr };
    for (const auto & damage : std::initializer_list<void (*)(View &)>{ [](View & w) { w.d_enc = 0; }, [](View & w) { w.pred_hidden = 64; }, [](View & w) { w.joint_n = 65; }, [](View & w) { w.joint_enc_w = nullptr; },
                                                                        [](View & w) { w.joint_out_b = nullptr; }, [](View & w) { w.lstm_b = nullptr; } }) {
        View bad = good;
        damage(bad);
        CHECK_EQ(decode(bad), -1);
    }
    View bad   = good;
    bad.lstm_b = no_bias;
    CHECK(decode(bad) == -1 && decode(good) == 0);
}

TEST("the mel spectrogram") {
    const MelFrontend mel(128);
    for (const int n : { 800, 1600, 5120, 16000, 16001, 20159, 48000 }) {
        std::vector<float> pcm(n);
        for (int i = 0; i < n; ++i)
            pcm[i] = 0.3f * std::sin(0.05f * i) * std::sin(0.0007f * i) + 0.1f * std::sin(0.9f * i) + uniform(-0.02f, 0.02f);
        const auto         want = slow_mel(pcm, 128);
        std::vector<float> got(want.size()), with_threads(want.size());
        CHECK(mel.compute(pcm, got) && mel.compute(pcm, with_threads, true));
        double worst = 0;
        for (size_t i = 0; i < want.size(); ++i) worst = std::max(worst, std::abs(got[i] - want[i]));
        CHECK(worst < 1e-3 && got == with_threads);
    }
    std::vector<float> out(128 * 4);
    CHECK(!mel.compute(std::vector<float>(319), out));   // Too short for a normalization.
    CHECK(!mel.compute(std::vector<float>(1600), out));  // Output too small.
    std::vector<float> silent(128 * 11);
    CHECK(mel.compute(std::vector<float>(1600), silent));
    for (const float v : silent) CHECK(std::isfinite(v) && std::abs(v) < 1e-3f);
}

}  // namespace cex
