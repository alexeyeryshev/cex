// The control commands that are the same in every app: settings, history, state, and dictation. `src/app` adds the others,
// for example "window" and "screenshot".
//
//   add_store_commands(commands, settings, history);
//   add_state_commands(commands, settings, [&] { return AppState{ .mode = "listening", ... }; });
//   add_dictation_commands(commands, { .now = ..., .start = ..., .stop = ..., .cancel = ..., .quit = ..., .quitting = ... });
#pragma once
#include "../store/history.hpp"
#include "../store/settings.hpp"
#include "control.hpp"

namespace cex {

// get, set, "settings --json", scope, motion, height, snippets, history, delete, clear-history, stats, diff, undo, and reload.
void add_store_commands(Commands & commands, SettingsStore & settings, HistoryStore & history);

struct AppState {
    std::string mode  = "hidden";   // Or listening, processing, error.
    std::string asr   = "loading";  // Or ready, unavailable.
    std::string pause = "running";
    std::string model;
    int         sample_rate = 0;
    bool        draft_ready = false, hud_visible = false, window_open = false, secure_input = false, cleanup_ready = false;
};
// state, "state --json", and inspect.
void add_state_commands(Commands & commands, const SettingsStore & settings, Fn<AppState()> state);

struct DictationHooks {
    enum Phase : uint8_t { idle, recording, finishing };
    Fn<Phase()> now;
    Fn<void()>  start, stop, cancel;
    Fn<bool()>  quit;      // False: the app finishes its work first, and then it quits.
    Fn<bool()>  quitting;  // True after such a request. A new dictation cannot start then.
};
// start, stop, toggle, cancel, and quit.
void add_dictation_commands(Commands & commands, DictationHooks hooks);

// Changes a setting and saves it. Returns the new value.
Reply change_setting(SettingsStore & settings, std::string_view key, std::string_view text);
// The id of a dictation, from the words of a command. "0", "x", and "-1" are errors.
Result<int64_t> parse_id(std::string_view words);

// Shows what the cleaning changed: "[-um] [+We] ship it".
std::string word_changes(std::string_view before, std::string_view after);

}  // namespace cex
