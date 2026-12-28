// The meetings for the command line. These functions do not need the app, so the program `cex` does not load its frameworks.
#pragma once
#include "../asr/engine.hpp"
#include "../base/command.hpp"
#include "library.hpp"

namespace cex {

// What a command needs from the program. The last two members have other values in the tests.
struct MeetingProgram {
    MeetingLibrary library;
    Settings       settings;      // For the rules of the text.
    std::string    model;         // The file of the speech model, for `import` and `transcribe-tracks`.
    std::string    hex_meetings;  // The folder of the meetings of Hex, for `import-hex`.

    Fn<Result<std::unique_ptr<Recognizer>>(const LoadOptions &)> open_model;  // Empty: libcexengine.dylib.
    Trash                                                        trash;       // Empty: /usr/bin/trash.
};
// `cex --meetings ARGS`: list, show, search, transcribe-tracks, import, import-hex, speaker, rename, delete, prompt, and mcp.
// `cex mcp ARGS` is the same as `cex --meetings mcp ARGS`: it serves until the end of the standard input.
CommandResult meetings_command(MeetingProgram program, CommandWords args);

// The texts of `list`, `show --json`, and `search`, also for the control socket.
std::string meeting_list(const MeetingLibrary & library, bool json, size_t limit);
std::string meeting_json(const Meeting & m, std::span<const MeetingLine> lines);
struct MeetingQuery {
    std::string_view text, meeting;  // An id, or the start of an id. Empty: all meetings.
    bool             fuzzy = true;
    size_t           limit = 20;
};
std::string search_meetings(const MeetingLibrary & library, const MeetingQuery & query, bool json);

}  // namespace cex
