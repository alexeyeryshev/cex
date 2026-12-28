// From the words of the speech model to the text that the app pastes. Pure functions: the clean-up model, the clipboard,
// and the scripts of the user are in other modules. This is the order after a dictation:
//
//     const Mode &  mode   = mode_for(settings, target);
//     std::string   text   = prepare_transcript(raw);
//     if (wants_cleanup(...)) text = co_await cleanup.run(...);                     // cleanup.hpp
//     TextAction    action = finish_transcript(text, settings, mode, target, last, activity, &stop_phrase);
//     // The history and the next `Continuation` get `action.record`.
//     // The script of the user changes `action.text`.
//     insert_clipboard(action.text, settings, clipboard::text);
#pragma once
#include "../store/settings.hpp"

namespace cex {

class StopPhrase;

// The place that gets the text.
struct TextTarget {
    std::string app, bundle_id, host;  // "Safari", "com.apple.Safari", and "github.com" (or the whole URL).
    std::string before_caret;          // The text before the caret, or empty if the app does not tell it.
    std::vector<std::string> screen_words;  // `screen_words(window_text)` from vocabulary.hpp.
};
// What the last dictation pasted, for a dictation that continues it.
struct Continuation {
    std::string text, bundle_id;
    uint64_t    activity = 0;  // Counts keys, clicks, and changes of the window. The same value means the same place.
};

struct TextAction {
    enum class Kind : uint8_t {
        paste,
        nothing,  // An empty text, or a command that the pipeline did.
        undo,     // "Scratch that": the app undoes the last paste.
    } kind = Kind::paste;
    std::string text;
    bool        send = false;  // Press Return after the paste.
    std::string record;        // The text before the rules of the mode, for the history and the next `Continuation`.
};

// The mode for the target: an exact host, a parent domain, an app, or the global mode. The result is `Mode{}` if no mode
// matches, if the user did not change the modes, or if they are off.
const Mode & mode_for(const Settings & s, const TextTarget & target);
// "github.com" from "https://www.github.com:443/path". Empty if the text is not a web address.
std::string host_of(std::string_view url);

// The steps before the clean-up model, and the steps after it.
std::string prepare_transcript(std::string_view raw);
TextAction  finish_transcript(std::string_view cleaned, const Settings & s, const Mode & mode, const TextTarget & target, const Continuation * before, uint64_t activity,
                              const StopPhrase * stop = nullptr);
// Only the form of the sentences and the replacements: for files, meetings, and a second transcription in the history.
std::string plain_transcript(std::string_view raw, const Settings & s);
// Writes the text of the clipboard for "paste clipboard". Reads the clipboard only if the user said this phrase.
void insert_clipboard(std::string & text, const Settings & s, const Fn<std::string()> & clipboard);

bool has_words(std::string_view text);  // False for "...", the live text of a noise.

}  // namespace cex
