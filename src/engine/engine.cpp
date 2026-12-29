// libcexengine.dylib: transcribe.cpp with a faster mel front end, a faster decoder, and a faster start.
#include "../asr/engine.hpp"
#include "../asr/invented.hpp"
#include "../asr/piece.hpp"
#include "../audio/file.hpp"
#include "../audio/pauses.hpp"
#include "../base/clock.hpp"
#include "../base/log.hpp"
#include "../base/paths.hpp"
#include "../base/text.hpp"
#include "cold_start.hpp"
#include "decoder.hpp"
#include "mel.hpp"
#include "transcribe.h"
#include "transcribe/parakeet.h"

#include <algorithm>
#include <cstring>
#include <memory>
#include <pthread.h>
#include <thread>

namespace cex {
namespace {

std::unexpected<Error> engine_error(std::string_view what, transcribe_status s) { return fail("{}: {}", what, transcribe_status_string(s)); }

void interactive() { pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0); }

// The parameters of a run point into the options, so this object must live as long as the run.
class RunParams : NoCopy {
  public:
    RunParams(const SpeechOptions & o, SpeechInfo::Vocabulary support, bool live) {
        transcribe_run_params_init(&params);
        // The default also finds the time of each word, which costs time with some models.
        params.timestamps = o.word_times ? TRANSCRIBE_TIMESTAMPS_AUTO : TRANSCRIBE_TIMESTAMPS_NONE;
        if (!o.language.empty()) params.language = o.language.c_str();
        if (o.vocabulary.empty() || support == SpeechInfo::Vocabulary::none || (live && support != SpeechInfo::Vocabulary::always)) return;
        for (const auto & term : o.vocabulary) {
            const auto index = static_cast<int32_t>(terms_.size());
            terms_.push_back(term.text.c_str());
            if (term.from_screen) from_screen_.push_back(index);
            for (const auto & s : term.sounds_like) sounds_.push_back(s.c_str()), sound_terms_.push_back(index);
        }
        params.vocabulary   = terms_.data();
        params.n_vocabulary = static_cast<int32_t>(terms_.size());
        if (support != SpeechInfo::Vocabulary::always) return;
        transcribe_parakeet_vocabulary_ext_init(&parakeet_);
        parakeet_.boost              = -1;  // The value of the model.
        parakeet_.sounds_like        = sounds_.data();
        parakeet_.sounds_like_term   = sound_terms_.data();
        parakeet_.n_sounds_like      = static_cast<int32_t>(sounds_.size());
        parakeet_.contextual_terms   = from_screen_.data();
        parakeet_.n_contextual_terms = static_cast<int32_t>(from_screen_.size());
        params.family                = &parakeet_.ext;
    }
    transcribe_run_params params;

  private:
    std::vector<const char *>          terms_, sounds_;
    std::vector<int32_t>               sound_terms_, from_screen_;
    transcribe_parakeet_vocabulary_ext parakeet_;
};

class Model final : public Recognizer {
  public:
    ~Model() override {
        live_.reset();
        session_.reset();
        if (model_) transcribe_model_free(model_);
    }

    transcribe_status load(const LoadOptions & o) {
        static const bool verbose = !environment("CEX_VERBOSE").empty();
        if (!verbose) transcribe_log_set(nullptr, nullptr);
        threads_ = std::clamp(o.threads, 1, 64);
        transcribe_model_load_params lp;
        transcribe_model_load_params_init(&lp);
        lp.backend  = o.gpu ? TRANSCRIBE_BACKEND_METAL : TRANSCRIBE_BACKEND_CPU;
        auto status = transcribe_model_load_file(o.path.c_str(), &lp, &model_);
        if (status && o.gpu && o.fallback) {
            lp.backend = TRANSCRIBE_BACKEND_CPU;
            status     = transcribe_model_load_file(o.path.c_str(), &lp, &model_);
        }
        if (!status) status = new_session(session_);
        if (!status) read_info();
        return status;
    }
    // CEX_STOCK=1 keeps the engine's own mel and decoder, as a reference for the tests.
    static bool stock() {
        static const bool on = !environment("CEX_STOCK").empty();
        return on;
    }
    static void install_hooks() {
        if (stock()) return;
        transcribe_parakeet_set_mel_hook(on_mel, nullptr);
        transcribe_parakeet_set_decode_hook(on_decode, nullptr);
    }
    void read_decoder(const std::string & path) { decoder_ = RnntDecoder::from_gguf(path); }
    // Computes the spectrogram before the model is ready. `run` with the same samples then uses it.
    void prepare(std::span<const float> pcm) {
        std::vector<float> mel(static_cast<size_t>(MelFrontend::frames_for(pcm.size())) * static_cast<size_t>(mel_.bands()));
        if (mel_.compute(pcm, mel)) ready_pcm_ = pcm, ready_mel_ = std::move(mel);
    }

    const SpeechInfo & info() const override { return info_; }

    Result<Transcript> run(std::span<const float> pcm, const SpeechOptions & options, std::stop_token stop) override {
        if (pcm.empty() || pcm.size() > INT32_MAX) return fail("the recording contains no audio");
        const auto      start = Clock::now();
        const auto      session = session_.get();
        const Use       use(*this, std::move(stop));
        const RunParams params(options, info_.vocabulary, false);
        transcribe_reset_timings(session);
        const auto status = transcribe_run(session, pcm.data(), static_cast<int>(pcm.size()), &params.params);
        if (transcribe_was_aborted(session)) return std::unexpected(kCancelled);
        if (status) return engine_error("transcription failed", status);
        Transcript t = result(session, transcribe_full_text(session));
        t.audio_ms   = static_cast<double>(pcm.size()) / 16;
        t.run_ms     = ms_since(start);
        if (options.word_times) read_words(t);
        if (info_.architecture != "parakeet") remove_invented(t, info_.vocabulary == SpeechInfo::Vocabulary::offline ? options.vocabulary : std::span<const SpeechTerm>());
        return t;
    }

    // A stream has a session of its own, so other audio can run between two blocks of the stream.
    Result<> begin(const SpeechOptions & options) override {
        reset();
        if (const auto s = new_session(live_)) return engine_error("cannot start the live text", s);
        const Use                use(*this, {});
        const RunParams          params(options, info_.vocabulary, true);
        transcribe_stream_params sp;
        transcribe_stream_params_init(&sp);
        transcribe_parakeet_buffered_stream_ext buffered;
        if (transcribe_model_accepts_ext_kind(model_, TRANSCRIBE_EXT_SLOT_STREAM, TRANSCRIBE_EXT_KIND_PARAKEET_BUFFERED_STREAM)) {
            // Blocks of 80 ms with 1.6 s before and 80 ms after them.
            transcribe_parakeet_buffered_stream_ext_init(&buffered);
            buffered.left_ms = 1600, buffered.chunk_ms = 80, buffered.right_ms = 80;
            sp.family = &buffered.ext;
            if (transcribe_stream_begin(live_.get(), &params.params, &sp) == TRANSCRIBE_OK) return {};
            transcribe_stream_reset(live_.get());
            sp.family = nullptr;
        }
        if (const auto s = transcribe_stream_begin(live_.get(), &params.params, &sp)) return engine_error("cannot start the live text", s);
        return {};
    }
    Result<std::optional<std::string>> feed(std::span<const float> pcm, std::stop_token stop) override {
        const Use                use(*this, std::move(stop));
        transcribe_stream_update update;
        transcribe_stream_update_init(&update);
        const auto status = transcribe_stream_feed(live_.get(), pcm.data(), static_cast<int>(pcm.size()), &update);
        if (transcribe_was_aborted(live_.get())) return std::unexpected(kCancelled);
        if (status) return engine_error("live text failed", status);
        return update.result_changed ? stream_text() : std::nullopt;
    }
    Result<Transcript> finish(std::stop_token stop) override {
        const auto               start = Clock::now();
        const Use                use(*this, std::move(stop));
        transcribe_stream_update update;
        transcribe_stream_update_init(&update);
        const auto status = transcribe_stream_finalize(live_.get(), &update);
        if (transcribe_was_aborted(live_.get())) return std::unexpected(kCancelled);
        if (status) return engine_error("live text failed", status);
        Transcript t = result(live_.get(), stream_text().value_or(transcribe_full_text(live_.get())));
        t.audio_ms   = static_cast<double>(update.input_received_ms);
        t.run_ms     = ms_since(start);
        return t;
    }
    void reset() override { live_.reset(); }

  private:
    // The engine calls the hooks on the thread of the run, but it does not tell them which model runs.
    struct Use : NoCopy {
        Use(Model & m, std::stop_token stop) : model(m), assist(stock() ? nullptr : m.decoder_.get()) { model.stop_ = std::move(stop), active_ = &model; }
        ~Use() { active_ = nullptr, model.stop_ = {}; }
        Model &                   model;
        const RnntDecoder::Assist assist;
    };
    static inline thread_local Model * active_ = nullptr;

    using Session = std::unique_ptr<transcribe_session, decltype([](transcribe_session * s) { transcribe_session_free(s); })>;
    transcribe_status new_session(Session & session) {
        transcribe_session_params sp;
        transcribe_session_params_init(&sp);
        sp.n_threads = threads_;
        if (const auto s = transcribe_session_init(model_, &sp, std::out_ptr(session))) return s;
        transcribe_set_abort_callback(session.get(), [](void * self) { return static_cast<Model *>(self)->stop_.stop_requested(); }, this);
        return TRANSCRIBE_OK;
    }

    static int on_mel(const float * pcm, size_t n, int n_mels, int n_fft, int win, int hop, float pre, int pad, int norm, float * out, int max_frames, int * n_frames, void *) noexcept {
        constexpr int kZerosAtEdges = 1, kPerBand = 0;
        Model * const m      = active_;
        const int     frames = MelFrontend::frames_for(n);
        if (!m || n_mels != m->mel_.bands() || n_fft != MelFrontend::kFft || win != MelFrontend::kWindow || hop != MelFrontend::kHop || pre != 0.97f || pad != kZerosAtEdges || norm != kPerBand ||
            frames > max_frames) {
            log("the engine uses its own spectrogram: {} bands, FFT {}, window {}, hop {}, pre-emphasis {}, edges {}, normalization {}", n_mels, n_fft, win, hop, pre, pad, norm);
            return -1;
        }
        const std::span<float> to(out, static_cast<size_t>(frames) * static_cast<size_t>(n_mels));
        if (pcm == m->ready_pcm_.data() && n == m->ready_pcm_.size() && m->ready_mel_.size() == to.size()) std::ranges::copy(m->ready_mel_, out);
        else if (!m->mel_.compute({ pcm, n }, to, true)) return -1;
        *n_frames = frames;
        return 0;
    }
    static int on_decode(const transcribe_parakeet_decoder_weights_view * w, const float * enc, int frames, float * h, float * c, int * last, int offset, transcribe_parakeet_emitted_token * out,
                         int cap, int * n, transcribe_parakeet_decode_capture * capture, void *) noexcept {
        const int status = active_ && active_->decoder_ ? active_->decoder_->decode(*w, enc, frames, h, c, last, offset, out, cap, n, capture) : -1;
        if (status) log("the engine uses its own decoder");
        return status;
    }

    void read_info() {
        transcribe_capabilities caps;
        transcribe_capabilities_init(&caps);
        if (transcribe_model_get_capabilities(model_, &caps) == TRANSCRIBE_OK) {
            info_.streams      = caps.supports_streaming;
            info_.max_audio_ms = std::max<int64_t>(caps.max_audio_ms, 0);
        }
        info_.architecture = transcribe_model_arch_string(model_);
        info_.gpu          = !starts_ascii(transcribe_model_backend(model_), "cpu");  // The GPU is "MTL0".
        if (transcribe_model_accepts_ext_kind(model_, TRANSCRIBE_EXT_SLOT_RUN, TRANSCRIBE_EXT_KIND_PARAKEET_VOCABULARY)) info_.vocabulary = SpeechInfo::Vocabulary::always;
        else if (transcribe_model_supports(model_, TRANSCRIBE_FEATURE_VOCABULARY)) info_.vocabulary = SpeechInfo::Vocabulary::offline;
    }
    [[nodiscard]] std::optional<std::string> stream_text() const {
        transcribe_stream_text text;
        transcribe_stream_text_init(&text);
        if (transcribe_stream_get_text(live_.get(), &text) != TRANSCRIBE_OK || !text.full_text) return {};
        return std::string(text.full_text, text.full_text_bytes);
    }
    [[nodiscard]] static Transcript result(const transcribe_session * session, std::string text) {
        Transcript t{ .text = std::move(text), .language = transcribe_detected_language(session) };
        transcribe_timings timings;
        transcribe_timings_init(&timings);
        if (transcribe_get_timings(session, &timings) == TRANSCRIBE_OK) t.encode_ms = timings.encode_ms, t.decode_ms = timings.decode_ms;
        return t;
    }
    // The times of words, or of segments if the model does not know the words.
    void read_words(Transcript & t) const {
        const auto session = session_.get();
        const auto kind = transcribe_returned_timestamp_kind(session);
        const auto add  = [&](const auto & row) {
            if (row.text && *row.text) t.words.push_back({ row.t0_ms, row.t1_ms, row.text });
        };
        if (kind == TRANSCRIBE_TIMESTAMPS_WORD || kind == TRANSCRIBE_TIMESTAMPS_TOKEN) {
            for (int i = 0; i < transcribe_n_words(session); ++i) {
                transcribe_word w;
                transcribe_word_init(&w);
                if (transcribe_get_word(session, i, &w) == TRANSCRIBE_OK) add(w);
            }
        } else if (kind == TRANSCRIBE_TIMESTAMPS_SEGMENT) {
            for (int i = 0; i < transcribe_n_segments(session); ++i) {
                transcribe_segment s;
                transcribe_segment_init(&s);
                if (transcribe_get_segment(session, i, &s) == TRANSCRIBE_OK) add(s);
            }
        }
    }

    transcribe_model *           model_   = nullptr;
    int                          threads_ = 4;
    Session                      session_, live_;
    SpeechInfo                   info_;
    std::stop_token              stop_;
    MelFrontend                  mel_{ 128 };
    std::unique_ptr<RnntDecoder> decoder_;
    std::span<const float>       ready_pcm_;
    std::vector<float>           ready_mel_;
};

Result<std::unique_ptr<Recognizer>> open(const LoadOptions & options) {
    // The model stays in the memory of the GPU for 3 minutes after each run. The engine makes 200 requests for each second of
    // this value, and memory.cpp makes them slower.
    ::setenv("GGML_METAL_RESIDENCY_KEEP_ALIVE_S", "1", 0);
    auto model = std::make_unique<Model>();
    if (const auto s = model->load(options)) return engine_error("cannot load the model", s);
    model->read_decoder(options.path);
    Model::install_hooks();
    (void) model->run(std::vector<float>(8'000), {}, {});  // The first run is slow, because it prepares the GPU programs.
    return model;
}

Result<Transcript> transcribe_file(const LoadOptions & options, const std::string & path, const SpeechOptions & speech) {
    interactive();
    begin_cold_start();
    auto &                     model = *new Model;  // Not freed: the kernel reclaims the process faster than Metal can.
    Result<std::vector<float>> pcm;
    transcribe_status          status;
    double                     load_ms;
    {
        const std::jthread audio([&] {
            interactive();
            if ((pcm = read_audio(path))) model.prepare(*pcm);
        });
        const std::jthread decoder([&] {
            interactive();
            model.read_decoder(options.path);
        });
        const auto start = Clock::now();
        status           = model.load(options);
        load_ms          = ms_since(start);
    }
    if (!pcm) return std::unexpected(pcm.error());
    if (status) return engine_error("cannot load the model", status);
    if (pcm->empty()) return fail("the file contains no audio");
    Model::install_hooks();
    Transcript all{ .audio_ms = static_cast<double>(pcm->size()) / 16, .load_ms = load_ms };
    for (const auto part : split_audio(*pcm, piece_window(model.info()))) {
        auto t = transcribe_piece(part, 0, speech, [&](std::span<const float> sound, const SpeechOptions & o) { return model.run(sound, o, {}); });
        if (!t) return t;
        append(all, std::move(*t), samples_to_ms(static_cast<size_t>(part.data() - pcm->data())));
    }
    return all;
}

}  // namespace
}  // namespace cex

extern "C" constexpr cex::EngineLibrary cex_engine_library{ cex::open, cex::transcribe_file };
