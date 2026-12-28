#include "../engine_api.h"

#include "audio_file.hpp"
#include "cold_start.hpp"
#include "decoder.hpp"
#include "mel.hpp"
#include "transcribe.h"
#include "transcribe/parakeet.h"

#include <pthread.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <optional>
#include <thread>

using Clock = std::chrono::steady_clock;

namespace {

double since(Clock::time_point t) { return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); }

int fail(char * error, size_t cap, const std::string & message) {
    if (error && cap) std::snprintf(error, cap, "%s", message.c_str());
    return 1;
}

void interactive() { pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0); }

}  // namespace

struct CexEngine {
    transcribe_model *                model   = nullptr;
    transcribe_session *              session = nullptr;
    cex::MelFrontend                  mel{ 128 };
    std::unique_ptr<cex::RnntDecoder> decoder;
    std::string                       text;

    // The spectrogram that the cold path computes while the model loads.
    const float *      ready_pcm = nullptr;
    size_t             ready_samples = 0;
    std::vector<float> ready_mel;

    ~CexEngine() {
        transcribe_parakeet_set_mel_hook(nullptr, nullptr);
        transcribe_parakeet_set_decode_hook(nullptr, nullptr);
        if (session) transcribe_session_free(session);
        if (model) transcribe_model_free(model);
    }

    static int on_mel(const float * pcm, size_t n, int n_mels, int n_fft, int win, int hop, float pre, int pad, int norm,
                      float * out, int max_frames, int * n_frames, void * self) noexcept {
        auto &    e      = *static_cast<CexEngine *>(self);
        const int frames = cex::MelFrontend::frames_for(n);
        if (n_mels != e.mel.bands() || n_fft != cex::MelFrontend::kFft || win != cex::MelFrontend::kWindow ||
            hop != cex::MelFrontend::kHop || pre != 0.97f || pad != 0 || norm != 0 || frames > max_frames)
            return -1;
        const size_t total = static_cast<size_t>(frames) * n_mels;
        if (pcm == e.ready_pcm && n == e.ready_samples && e.ready_mel.size() == total) {
            std::memcpy(out, e.ready_mel.data(), total * sizeof(float));
        } else if (!e.mel.compute({ pcm, n }, { out, total })) {
            return -1;
        }
        *n_frames = frames;
        return 0;
    }

    static int on_decode(const transcribe_parakeet_decoder_weights_view * w, const float * enc, int frames, float * h,
                         float * c, int * last, int offset, transcribe_parakeet_emitted_token * out, int cap, int * n,
                         transcribe_parakeet_decode_capture * capture, void * self) noexcept {
        auto & e = *static_cast<CexEngine *>(self);
        return e.decoder ? e.decoder->decode(*w, enc, frames, h, c, last, offset, out, cap, n, capture) : -1;
    }

    transcribe_status load(const char * path) {
        if (!std::getenv("CEX_VERBOSE")) transcribe_log_set(nullptr, nullptr);
        transcribe_model_load_params lp;
        transcribe_model_load_params_init(&lp);
        lp.backend = TRANSCRIBE_BACKEND_METAL;
        if (const auto s = transcribe_model_load_file(path, &lp, &model)) return s;
        transcribe_session_params sp;
        transcribe_session_params_init(&sp);
        sp.n_threads = 4;
        return transcribe_session_init(model, &sp, &session);
    }

    // CEX_STOCK=1 keeps the engine's own mel and decoder, as a reference for the tests.
    void install_hooks() {
        if (std::getenv("CEX_STOCK")) return;
        transcribe_parakeet_set_mel_hook(on_mel, this);
        transcribe_parakeet_set_decode_hook(on_decode, this);
    }

    transcribe_status run(const float * pcm, size_t n, CexTimings & t) {
        const auto            start = Clock::now();
        transcribe_run_params rp;
        transcribe_run_params_init(&rp);
        transcribe_reset_timings(session);
        const auto status = transcribe_run(session, pcm, static_cast<int>(n), &rp);
        t.run_ms          = since(start);
        t.audio_ms        = static_cast<double>(n) / 16.0;
        transcribe_timings tm;
        transcribe_timings_init(&tm);
        if (transcribe_get_timings(session, &tm) == TRANSCRIBE_OK) {
            t.encode_ms = tm.encode_ms;
            t.decode_ms = tm.decode_ms;
        }
        if (status == TRANSCRIBE_OK) text = transcribe_full_text(session);
        return status;
    }
};

extern "C" {

CexEngine * cex_engine_open(const char * model_path, char * error, size_t cap) {
    auto e = std::make_unique<CexEngine>();
    if (const auto s = e->load(model_path)) return fail(error, cap, std::string("cannot load the model: ") + transcribe_status_string(s)), nullptr;
    e->decoder = cex::RnntDecoder::from_gguf(model_path);
    e->install_hooks();
    return e.release();
}

void cex_engine_close(CexEngine * engine) { delete engine; }

int cex_engine_run(CexEngine * e, const float * pcm, size_t n, const char ** text, CexTimings * timings, char * error, size_t cap) {
    CexTimings t{};
    if (const auto s = e->run(pcm, n, t)) return fail(error, cap, std::string("transcription failed: ") + transcribe_status_string(s));
    *text = e->text.c_str();
    if (timings) *timings = t;
    return 0;
}

int cex_engine_transcribe_file(const char * model_path, const char * audio_path, const char ** text, CexTimings * timings, char * error, size_t cap) {
    interactive();
    cex::begin_cold_start();
    auto * e = new CexEngine;  // Not freed: the kernel reclaims the process faster than Metal can.

    std::expected<std::vector<float>, std::string> pcm;
    std::thread audio([&] {
        interactive();
        pcm = cex::read_audio(audio_path);
        if (!pcm) return;
        const size_t total = static_cast<size_t>(cex::MelFrontend::frames_for(pcm->size())) * e->mel.bands();
        e->ready_mel.resize(total);
        if (e->mel.compute(*pcm, e->ready_mel)) {
            e->ready_pcm     = pcm->data();
            e->ready_samples = pcm->size();
        }
    });
    std::thread decoder([&] {
        interactive();
        e->decoder = cex::RnntDecoder::from_gguf(model_path);
    });

    CexTimings t{};
    const auto start  = Clock::now();
    const auto status = e->load(model_path);
    t.load_ms         = since(start);
    audio.join();
    decoder.join();
    if (!pcm) return fail(error, cap, pcm.error());
    if (status) return fail(error, cap, std::string("cannot load the model: ") + transcribe_status_string(status));
    if (pcm->empty()) return fail(error, cap, "the file contains no audio");
    e->install_hooks();
    if (const auto s = e->run(pcm->data(), pcm->size(), t)) return fail(error, cap, std::string("transcription failed: ") + transcribe_status_string(s));
    *text = e->text.c_str();
    if (timings) *timings = t;
    return 0;
}

}  // extern "C"
