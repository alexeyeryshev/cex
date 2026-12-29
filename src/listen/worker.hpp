// The program behind `cex --voice-pcm MODE`: another app sends the sound of its microphone and gets the commands.
//
//   stdin    16 kHz mono audio in signed 16-bit samples. In the mode `focus`, one byte with the surface comes before each
//            10 ms: `b` board, `s` sessions, `d` dictation, `-` standby, `v` captions. In that place, a line
//            `@{"motions":[...],"hints":[...]}` replaces the lexicon.
//   stdout   One JSON record per line: "ready", then for each phrase a "start", previews, and one last record.
//
// The program has no microphone, no network, and no history.
#pragma once
#include "../asr/engine.hpp"
#include "../audio/pauses.hpp"
#include "phrases.hpp"

namespace cex::listen {

inline constexpr size_t kFrame    = 160;             // 10 ms.
inline constexpr size_t kLongest  = 12 * 16'000;     // A longer phrase is not a command.
inline constexpr size_t kLeadIn   = 3'840;           // The sound before the voice starts: the first consonants.
inline constexpr size_t kMinVoice = 640;

// Compares the level with the noise of the room and with the voice of the speaker. A command comes from a clear voice, and a
// quiet sound must not start a phrase. So these rules have fixed levels, unlike the ones of a dictation.
class LevelGate {
  public:
    struct Flags {
        bool speech = false, quiet = false;
    };
    void  begin() { voice_ = 0; }            // A new phrase.
    void  learn(float rms, size_t samples);  // The sound of the room between two phrases.
    Flags add(float rms, size_t samples);

  private:
    float room_ = 0.010f, voice_ = 0;
};

// Cuts the audio into phrases.
class Gate {
  public:
    enum class Edge : uint8_t { none, start, decode, discard };
    Edge push(std::span<const float> samples, Mode mode);

    std::vector<float> take;  // The phrase, with the lead-in.
    bool               active = false, overflow = false;
    size_t             voiced = 0, quiet = 0;  // Samples with a voice, and samples of silence at the end.
    size_t             release = 0;            // The silence that ends the phrase.

  private:
    LevelGate          level_;
    std::vector<float> before_;
};

// The time between two previews of a caption follows the time of a decode.
size_t      caption_interval(int64_t decode_us);
std::string join_caption(std::string_view before, std::string_view chunk);

struct Heard {
    std::string text;
    int64_t     us = 0;  // The time of the decode.
};

class Worker : NoCopy {
  public:
    using Decode = Fn<Result<std::string>(std::span<const float> pcm, const std::vector<std::string> & hints)>;
    using Write  = Fn<void(std::string_view line)>;

    // Without a mode, the audio names the surface.
    Worker(std::optional<Mode> mode, Decode decode, Write write);
    Result<>           feed(std::span<const uint8_t> bytes);
    [[nodiscard]] bool complete() const { return !low_ && !reading_ && want_tag_ == focus_; }  // Not in the middle of a packet.

  private:
    Result<>      control(char byte);
    Result<>      frame();
    void          preview_moves();
    void          preview_caption(bool cut);
    Result<>      finish_caption(bool heard);
    Result<>      finish_command(bool heard, bool early);
    Result<Heard> decode(std::vector<float> pcm);
    void          write(std::string_view action, const Heard & heard = {}, const std::vector<Intent> & steps = {});

    Decode               decode_;
    Write                write_;
    Mode                 mode_;
    const bool           focus_;
    bool                 want_tag_, reading_ = false;
    std::optional<uint8_t> low_;
    std::string          catalog_;
    std::vector<float>   frame_;
    Lexicon              lexicon_;
    Gate                 gate_;
    uint64_t             phrase_ = 0;
    size_t               sample_ = 0, next_preview_ = kLongest;
    bool                 stale_ = false;        // The surface or the lexicon changed during the phrase.
    std::optional<Heard> early_;                // The decode in the silence at the end, until the phrase really ends.
    bool                 continuation_ = false;  // The phrase follows a command: "then left".
    Mode                 follow_mode_ = Mode::standby;
    size_t               follow_until_ = 0;
    std::string          caption_;              // The text of a caption before the present chunk.
};

// Reads stdin until its end. Returns the exit code. `mode` is standby, board, dictation, opencode, or focus.
int run_voice_pcm(std::string_view mode, const LoadOptions & model);

}  // namespace cex::listen
