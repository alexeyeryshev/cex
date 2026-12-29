// The words of one piece of a recording.
//
//     auto t = transcribe_piece(pcm, 0, options, [&](auto sound, const auto & o) { return model.run(with_silence(sound), o, stop); });
#pragma once
#include "engine.hpp"

namespace cex {

// Runs a model on a piece, and corrects two errors that models make: they invent words for silence, and sometimes they miss all
// words of a piece. The first `before` samples of `pcm` are not in the piece, but they can help the model.
Result<Transcript> transcribe_piece(std::span<const float> pcm, size_t before, const SpeechOptions & options,
                                    Fn<Result<Transcript>(std::span<const float> sound, const SpeechOptions & options)> run);

// The most samples that a model transcribes well in one piece. Cut longer audio with `split_audio`.
size_t piece_window(const SpeechInfo & info);

// The end of a sentence needs some silence, and a model invents words for a very short clip.
std::vector<float> with_silence(std::span<const float> pcm);

// Adds the text, the words, and the run times of the next piece. It starts at `ms`. Two languages are the same as no language.
void append(Transcript & to, Transcript piece, int64_t ms);
// Joins the texts of pieces with one space, but without a space before a punctuation mark.
std::string join_pieces(std::span<const std::string> texts);

bool ends_with_question(std::string_view text);

}  // namespace cex
