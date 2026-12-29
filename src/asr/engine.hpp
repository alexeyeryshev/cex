// The interface of libcexengine.dylib. A program loads the library when it needs speech recognition for the first time,
// so `cex history` and an idle app do not pay for Metal and the engine. The library and the programs come from one
// build, so C++ types can cross the border.
#pragma once
#include "../base/core.hpp"

#include <span>
#include <stop_token>

namespace cex {

// 16 kHz mono audio.
using Pcm = std::shared_ptr<const std::vector<float>>;
inline Pcm make_pcm(std::vector<float> samples) { return std::make_shared<const std::vector<float>>(std::move(samples)); }

struct LoadOptions {
    std::string path;
    bool        gpu      = true;
    bool        fallback = false;  // Use the CPU if the GPU cannot load the model.
    int         threads  = 4;
    bool        operator==(const LoadOptions &) const = default;
};

// What a loaded model can do.
struct SpeechInfo {
    std::string architecture;     // "parakeet", "whisper", ...
    bool        gpu     = false;
    bool        streams = false;  // Live text.
    enum class Vocabulary : uint8_t { none, offline, always } vocabulary = Vocabulary::none;
    int64_t     max_audio_ms = 0;  // 0: no limit.
};

struct SpeechTerm {
    std::string              text;
    std::vector<std::string> sounds_like;
    bool                     from_screen = false;  // On the screen now, so a similar sound is enough also for a short word.
};
struct SpeechOptions {
    std::string             language;  // Empty: the model decides.
    std::vector<SpeechTerm> vocabulary;
    bool                    word_times = false;  // Also returns the time of each word. This takes longer.
};
struct SpokenWord {
    int64_t     start_ms = 0, end_ms = 0;
    std::string text;
};
struct Transcript {
    std::string             text;
    std::string             language;  // "en". Empty if the options have a language, or if the model does not tell what it heard.
    std::vector<SpokenWord> words;
    double                  audio_ms = 0, load_ms = 0, run_ms = 0, encode_ms = 0, decode_ms = 0;
};

inline const Error kCancelled{ "cancelled" };

// A loaded model. One thread at a time uses it.
class Recognizer : public NoCopy {
  public:
    virtual ~Recognizer()                              = default;
    [[nodiscard]] virtual const SpeechInfo & info() const = 0;
    // The result is `kCancelled` soon after a request to stop. A stream continues after this.
    virtual Result<Transcript> run(std::span<const float> pcm, const SpeechOptions & options, std::stop_token stop) = 0;

    // Live text: `begin`, `feed` for each block of audio, and `finish`. `reset` ends a stream without a result.
    virtual Result<>                           begin(const SpeechOptions & options)                       = 0;
    virtual Result<std::optional<std::string>> feed(std::span<const float> pcm, std::stop_token stop)     = 0;  // The whole text, if it changed.
    virtual Result<Transcript>                 finish(std::stop_token stop)                               = 0;
    virtual void                               reset()                                                    = 0;
};

struct EngineLibrary {
    Result<std::unique_ptr<Recognizer>> (*open)(const LoadOptions & options);
    // Reads the audio, prepares the decoder, and loads the model at the same time. The process must exit after this call:
    // the model stays allocated on purpose.
    Result<Transcript> (*transcribe_file)(const LoadOptions & model, const std::string & audio, const SpeechOptions & options);

    static Result<const EngineLibrary *> load();
};

}  // namespace cex

// The one symbol of the library.
extern "C" __attribute__((visibility("default"))) const cex::EngineLibrary cex_engine_library;
