// The commands that transcribe.
#include "tools.hpp"

#include "../asr/piece.hpp"
#include "../audio/file.hpp"
#include "../audio/pauses.hpp"
#include "../base/fields.hpp"
#include "../base/paths.hpp"
#include "../listen/worker.hpp"
#include "../models/catalog.hpp"
#include "../store/history.hpp"
#include "../text/pipeline.hpp"

namespace cex::cli {
namespace {

struct Job {
    LoadOptions   model;
    bool          stream = false;
    std::string   path;
    SpeechOptions options = {};
};
struct Done {
    std::string text;
    bool        gpu = false;
    int         rate = 0, channels = 0;  // Of the file.
    size_t      samples = 0;
    double      energy = 0;  // The sum of the squares.
    double      read_ms = 0, level_ms = 0, load_ms = 0, run_ms = 0;
};

// Transcribes a file of any length in pieces.
Result<Done> transcribe_pieces(const Job & job) {
    auto       start = Clock::now();
    const auto lap   = [&] { return ms_since(std::exchange(start, Clock::now())); };
    auto       file  = AudioReader::open(job.path);
    if (!file) return std::unexpected(file.error());
    // The model needs some time to load, so an empty file fails before that. `read(0)` only looks for a sample.
    if (const auto look = file->read(0); !look) return std::unexpected(look.error());
    if (file->at_end()) return fail("transcribe failed: the file contains no audio");
    Done done{ .rate = file->rate(), .channels = file->channels(), .read_ms = lap() };

    const auto engine = EngineLibrary::load();
    const auto model  = engine ? (*engine)->open(job.model) : std::unexpected(engine.error());
    if (!model) return fail("model load failed: {}", model.error().message);
    Recognizer & speech = **model;
    done.gpu            = speech.info().gpu;
    done.load_ms        = lap();
    if (job.stream && !speech.info().streams) return fail("model does not support streaming mode; retry without --stream");
    if (const auto ok = job.stream ? speech.begin(job.options) : Result<>{}; !ok) return std::unexpected(ok.error());

    std::vector<std::string> texts;
    do {
        const auto piece = file->next(piece_window(speech.info()));
        if (!piece) return std::unexpected(piece.error());
        const std::span<const float> pcm = *piece;
        done.samples += pcm.size(), done.read_ms += lap();
        done.energy += std::pow(level_of(pcm).rms, 2) * static_cast<double>(pcm.size()), done.level_ms += lap();
        if (job.stream) {
            constexpr size_t kStep = 3200;
            for (size_t at = 0; at < pcm.size(); at += kStep)
                if (const auto ok = speech.feed(pcm.subspan(at, std::min(kStep, pcm.size() - at)), {}); !ok) return fail("transcribe failed: {}", ok.error().message);
        } else {
            const auto t = transcribe_piece(pcm, 0, job.options, [&](std::span<const float> sound, const SpeechOptions & o) { return speech.run(sound, o, {}); });
            if (!t) return fail("transcribe failed: {}", t.error().message);
            texts.push_back(t->text);
        }
        done.run_ms += lap();
    } while (!file->at_end());
    if (job.stream) {
        const auto t = speech.finish({});
        if (!t) return fail("transcribe failed: {}", t.error().message);
        texts.push_back(t->text), done.run_ms += lap();
    }
    done.text = join_pieces(texts);
    return done;
}

Result<> save_audio(const std::string & from, const std::string & to) {
    return read_audio(from).and_then([&](const std::vector<float> & pcm) { return write_wav(to, pcm); });
}

// The language of this file, with the rules of the setting.
std::optional<std::string> language(Args & args) {
    const auto parse = [](std::string_view code) {
        Settings s;
        return set_setting(s, "model_lang", code) ? std::optional(s.model_lang) : std::nullopt;
    };
    return args.value("--lang", parse, "auto or ISO language code");
}

}  // namespace

CommandResult transcribe(Args & args) {
    const SettingsStore settings(data_path("settings.json"));
    const bool          json = args.flag("--json");
    const auto          lang = language(args);
    Job                 job{ .model = load_options(args, *settings), .path = std::string(args.word().value_or("")) };
    if (const auto why = args.mistake()) return wrong(*why);
    if (job.path.empty()) return wrong("expected <file>");
    job.options = speech_options(job.model, *settings);
    if (lang) job.options.language = speech_language(file_name(job.model.path), *lang);
    const auto d = transcribe_pieces(job);
    if (!d) return failed(d.error());
    return print_transcript({ .text = d->text, .audio_ms = static_cast<double>(samples_to_ms(d->samples)), .load_ms = d->load_ms, .run_ms = d->run_ms }, *settings, json);
}

CommandResult transcribe_wav(Args & args) {
    const SettingsStore settings(data_path("settings.json"));
    const auto          copy = args.value("--save-wav");
    const auto          lang = language(args);
    Job                 job{ .model = load_options(args, *settings), .stream = args.flag("--stream"), .path = std::string(args.word().value_or("")) };
    if (const auto why = args.mistake()) return wrong(*why);
    if (job.path.empty()) return wrong("flag --transcribe-wav requires an argument");

    job.options.language = speech_language(file_name(job.model.path), lang.value_or("auto"));  // As in Hex 4, the setting does not count.
    const auto d         = transcribe_pieces(job);
    if (!d) return failed(d.error());
    CommandResult     r;
    const std::string text     = plain_transcript(d->text, *settings);
    const auto        audio_ms = samples_to_ms(d->samples);
    if (copy && !save_audio(job.path, std::string(*copy))) r.err += std::format("warning: failed to write roundtrip WAV {}\n", *copy);
    if (args.given("--db")) {
        HistoryStore history(data_path("history.cexlog"), data_path("recordings"));
        const auto   added = history.add({ .created_ms = now_ms(), .audio_ms = static_cast<uint32_t>(audio_ms), .asr_ms = static_cast<uint32_t>(d->run_ms),
                                           .text = text, .app = "cli", .raw = d->text, .model = file_name(job.model.path) });
        if (added) tell_app();
        else r.err += std::format("warning: failed to record transcript into {}: {}\n", history.path(), added.error().message);
    }
    const auto level = static_cast<float>(10 * std::log10(std::max(d->energy / static_cast<double>(std::max<size_t>(d->samples, 1)), 1e-18)));
    r.out = std::format("transcript: {}\nmeta: backend={} mode={} src={}Hz/{}ch audio_ms={} peak_db={} mel_frames={} wav_us={:.0f} dsp_us={:.0f} load_ms={:.0f} asr_ms={:.0f}\n", text,
                        d->gpu ? "metal" : "cpu", job.stream ? "stream" : "offline", d->rate, d->channels, audio_ms, level, d->samples > 256 ? d->samples / 160 + 1 : 0, d->read_ms * 1000,
                        d->level_ms * 1000, d->load_ms, d->run_ms);
    return r;
}

CommandResult voice_pcm(Args & args) {
    const SettingsStore settings(data_path("settings.json"));
    const LoadOptions   model = load_options(args, *settings);
    const auto          mode  = args.word();
    if (const auto why = args.mistake()) return wrong(*why);
    if (!mode) return wrong("flag --voice-pcm requires an argument");
    return { .code = listen::run_voice_pcm(*mode, model) };
}

}  // namespace cex::cli
