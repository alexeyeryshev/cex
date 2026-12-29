// The control commands that are the same in every app: settings, history, state, and dictation. `src/app` adds the others,
// for example "window" and "screenshot".
//
//   add_store_commands(commands, settings, history);
//   add_state_commands(commands, settings, [&] { return AppState{ .mode = "listening", ... }; });
//   add_status_command(commands, [&] { return AppStatus{ .state = ..., .meeting = ..., .permissions = { { "microphone", "granted" } } }; });
//   add_dictation_commands(commands, { .now = ..., .start = ..., .stop = ..., .cancel = ..., .quit = ..., .quitting = ... });
//   add_login_command(commands, starts_at_login, set_starts_at_login);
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
    bool        live_preview = false;  // What the setting means for the model. The setting can be "auto".
};
// state, "state --json", inspect, and "get live_preview".
void add_state_commands(Commands & commands, const SettingsStore & settings, Fn<AppState()> state);

// For a person, and for a script that takes care of the app.
struct AppStatus {
    AppState    state;
    std::string meeting = "idle", meeting_id, meeting_title;  // Or recording, transcribing.
    int64_t     meeting_ms = 0;
    std::vector<std::pair<std::string_view, std::string_view>> permissions;  // { "microphone", "granted" }
};
// status: these values as JSON, with the version, the process, and the memory.
void add_status_command(Commands & commands, Fn<AppStatus()> status);

struct DictationHooks {
    enum Phase : uint8_t { idle, recording, finishing };
    Fn<Phase()> now;
    Fn<void()>  start, stop, cancel;
    Fn<bool()>  quit;        // False: the app finishes its work first, and then it quits.
    Fn<bool()>  quitting;    // True after such a request. A new dictation cannot start then.
    Fn<bool()>  busy;        // True: a dictation, a meeting, or other work needs the app.
    Fn<bool()>  paste_last;  // False: there is nothing to paste.
};
// start, stop, toggle, cancel, paste-last, quit, and "quit if-idle".
void add_dictation_commands(Commands & commands, DictationHooks hooks);

// "launch-at-login [on|off]". The functions run on another thread, because macOS can need some time.
void add_login_command(Commands & commands, Fn<bool()> starts_at_login, Fn<Result<>(bool on)> set);

// Changes a setting and saves it. Returns the new value.
Reply change_setting(SettingsStore & settings, std::string_view key, std::string_view text);
// The id of a dictation, from the words of a command. "0", "x", and "-1" are errors.
Result<int64_t> parse_id(std::string_view words);

// Shows what the cleaning changed: "[-um] [+We] ship it".
std::string word_changes(std::string_view before, std::string_view after);

}  // namespace cex
