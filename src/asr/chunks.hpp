// Dictations and long audio, in pieces. A piece ends at a pause.
//
//     TakeTranscriber take(speech, { .speech = options, .live = [this](const std::string & text) { hud.show(text); } });
//     take.feed(block.pcm);                 // Each block of the microphone.
//     take.prepare();                       // The user released the key. Some more audio can come.
//     const auto t = co_await take.finish();
//
// A long dictation is ready soon after its end, because the finished pieces are transcribed during the recording.
// Main thread only.
#pragma once
#include "speech.hpp"

namespace cex {

struct TakeOptions {
    SpeechOptions                        speech;
    Fn<void(const std::string & text)>   live;                     // Gets the live words. Empty: no live words.
    Fn<void(const std::string & text)>   early;                    // Gets the text that `finish` gives if only silence follows.
    Speech *                             draft           = nullptr;  // A model for the live words, if the main model cannot stream.
    bool                                 stream_is_final = false;  // The text of the stream is the result (`Settings::streaming`).
};

class TakeTranscriber : NoCopy {
  public:
    TakeTranscriber(Speech & speech, TakeOptions options);
    ~TakeTranscriber();  // Cancels the work.

    void feed(std::span<const float> pcm);
    // The words on the screen can arrive after the start. The pieces from now on use them.
    void set_vocabulary(std::vector<SpeechTerm> vocabulary);
    // Transcribes the audio until now, and then calls `early`. `finish` uses the result if only silence comes after it.
    void prepare();
    // The text is empty if nobody spoke. Call this one time, after the last `feed`.
    Task<Result<Transcript>> finish();

    [[nodiscard]] const std::vector<float> & audio() const;  // The whole recording.
    // The words until now, for a dictation that ends with an error. The live words fill the gaps.
    [[nodiscard]] std::string text() const;

  private:
    struct State;
    std::shared_ptr<State> state_;
};

// Transcribes audio of any length. Other jobs can run between two pieces. `speech` must live until the end.
Task<Result<Transcript>> transcribe_long(Speech & speech, Pcm pcm, SpeechOptions options = {}, std::stop_token stop = {}, Fn<void(double part)> progress = {});

// The most samples that a model transcribes well in one piece.
size_t piece_window(const SpeechInfo & info);
// Joins the texts of pieces with one space, but without a space before a punctuation mark.
std::string join_pieces(std::span<const std::string> texts);
// Models invent such a phrase for silence: "Thank you.", "Bye."
bool is_silence_phrase(std::string_view text);
bool ends_with_question(std::string_view text);

}  // namespace cex
