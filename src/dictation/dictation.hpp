// What the other parts of the app see of a dictation. The class `Dictation` is in service.hpp.
#pragma once
#include "../audio/microphone.hpp"

namespace cex {

// What the HUD, the menu bar, and the settings show.
struct DictationStatus {
    enum class Phase : uint8_t { idle, listening, transcribing, error } phase = Phase::idle;
    bool              hands_free = false;  // The recording continues without a key.
    std::string       live_text;           // Only with live words.
    std::string       message;             // The error, or a question during the recording.
    Clock::time_point started{};
    std::string       app;                 // The bundle id of the app that gets the text.
    bool              operator==(const DictationStatus &) const = default;
};

// How a dictation ended.
struct DictationResult {
    enum class Outcome : uint8_t {
        nothing,    // The user only touched the key, or said nothing.
        text,       // `text` went to the app in front.
        taken,      // `Dictation::take_text` has the text, and nothing else gets it.
        cancelled,
        failed,     // `DictationStatus::message` tells why.
    } outcome = Outcome::nothing;
    int64_t     history_id = 0;  // 0: not in the history.
    std::string text, raw, app;  // `raw` is what the speech model wrote, and `app` is a bundle id.
    double      release_to_paste_ms = 0;
};

}  // namespace cex
