// "Stop dictation" at the end of a hands-free dictation ends the dictation, and these words are not in the text.
//
//     StopPhrase stop(settings.stop_phrase_text);
//     if (stop.hears(live_text) || (silence_ms >= 400 && stop.after_silence())) finish();
//     finish_transcript(..., &stop);
//
// Whole words count, without case and punctuation: "Stop, dictation!" ends the dictation, "stop-dictation" does not.
#pragma once
#include "../base/core.hpp"

namespace cex {

// The phrase with single spaces, or an error for the user: a short phrase would end a dictation by accident.
Result<std::string> check_stop_phrase(std::string_view phrase);

class StopPhrase {
  public:
    explicit StopPhrase(std::string_view phrase);  // "stop dictation" replaces a phrase that is not valid.

    // Reads the live text after a change. The last words of live text are not certain, so the phrase counts if it is at
    // the end of two texts in a row. Each of the two functions returns true at most one time.
    bool hears(std::string_view live_text);
    // The live text did not change during a silence, so one text is enough.
    bool after_silence() { return !heard_ && ends_ && (heard_ = true); }

    [[nodiscard]] bool heard() const { return heard_; }

    // Removes the phrase from the end of the text, with the comma or the dash before it.
    void remove_from(std::string & text) const;

  private:
    std::string phrase_;
    bool        ends_ = false, heard_ = false;  // `ends_`: the phrase is at the end of the last text.
};

}  // namespace cex
