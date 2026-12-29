// Words that a model writes, but that nobody said.
//
//     remove_invented(transcript, prompt ? options.vocabulary : no_terms);
#pragma once
#include "engine.hpp"

namespace cex {

// Models learned from films that the last words are a credit: "Subtitles by the Amara.org community". This removes a credit at the end.
// `prompt` has the terms that the model could read. A model can repeat this list, so a sentence of such terms at the start or at the end
// goes too.
void remove_invented(Transcript & t, std::span<const SpeechTerm> prompt);

// Models write such a phrase for silence: "Thank you.", "Bye."
bool is_silence_phrase(std::string_view text);

}  // namespace cex
