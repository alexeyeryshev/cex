// Takes over the data of Hex: Hex 3 keeps JSON files, and Hex 4 keeps an SQLite database. The folders of Hex stay as they
// are: this module only reads them, and it opens a copy of the database.
//
//     const HexData data = read_hex(hex_folders());      // On any thread. About 0.1 s for 10,000 dictations.
//     data.summary();                                    // "10,000 transcripts, 2 modes, 9 settings", before the import.
//     const auto done = import_hex(data, settings, history, [&] { return captures.root(); });   // On the main thread.
//     show(done ? done->note() : done.error().message);  // "Imported 12 transcripts, 2 modes from Hex (1 skipped)."
//
// The import adds what is new and keeps what the user made in Cex. Only single settings get the values of Hex. A second
// import adds nothing twice. The files of Hex stay in their place: Cex gets clones, and a clone needs no space on the disk.
#pragma once
#include "../router/state.hpp"
#include "../store/history.hpp"
#include "../store/settings.hpp"

#include <deque>
#include <map>

namespace cex {

// The folders of Hex 4 and Hex 3 on this Mac that contain data, the newest version first.
std::vector<std::string> hex_folders();

// Everything that Cex can use.
struct HexData {
    std::map<std::string, std::string, std::less<>> values;     // Settings of Cex, as text for `set_setting`.
    std::vector<Binding>                            shortcuts;  // More shortcuts for the dictation. They come after those of Cex.
    std::vector<Replacement>                        replacements;
    std::vector<Snippet>                            snippets;
    std::vector<Term>                               vocabulary;
    std::vector<TextCommand>                        commands;
    std::vector<Mode>                               modes;
    std::optional<Press>                            press;      // Hex 3 has this without a shortcut: then it is for the present one.
    std::vector<std::string>                        skipped;    // What Cex does not have: "mode 'Chat': speech".

    // Where annotations go.
    struct Routes {
        std::optional<router::AutoSend>                                                   auto_send;
        std::optional<bool>                                                               smart;
        std::vector<std::tuple<router::Scope, std::string /*place*/, std::string /*to*/>> rules;
    };
    std::optional<Routes> routes;

    // Only Hex 4 has these.
    std::optional<router::Config> routing;
    std::vector<std::string>      captures;  // ".../screenshots/a.png", ".../annotations/1.hexannotation".
    std::string                   approval;  // The file with the approval of the scripts.

    std::vector<std::string> meeting_folders;  // Each has a folder for each meeting.
    size_t                   meetings = 0;

    std::vector<Entry>      history;  // `audio` is the path of the recording.
    std::deque<std::string> texts;    // The texts of `history`.
    size_t                  empty = 0, cancelled = 0;

    bool        has_settings = false, has_history = false;
    std::string settings_error, history_error;  // For the user. Empty if the files are good.

    [[nodiscard]] std::string summary() const;
};
// The first folder with a value for a setting wins, so give the newest version of Hex first.
HexData read_hex(std::span<const std::string> folders);

struct Imported {
    size_t                   transcripts = 0, duplicates = 0, empty = 0, cancelled = 0;
    size_t                   replacements = 0, modes = 0, terms = 0, snippets = 0, commands = 0, settings = 0;
    size_t                   screenshots = 0, recordings = 0, annotations = 0, meetings = 0;
    std::optional<size_t>    routes;  // No value: Hex has none, or Cex could not write them.
    bool                     hotkey = false, new_sounds = false, approval = false, has_history = false;  // `new_sounds`: a known term has more of them.
    bool                     hex4 = false;  // The routes are from Hex 4.
    std::vector<std::string> skipped;
    std::string              history_error;

    [[nodiscard]] size_t      skipped_transcripts() const { return duplicates + empty + cancelled; }
    [[nodiscard]] std::string files() const;  // "2 screenshots, 1 meeting"
    [[nodiscard]] std::string note() const;
};
// `captures` returns the folder for the captures of Cex. The settings of Hex can change it, so the import asks after them.
// The other data go into the folder of the settings. Fails if the settings of Hex are damaged, if there is no data, or if
// Cex cannot write its files.
Result<Imported> import_hex(const HexData & data, SettingsStore & settings, HistoryStore & history, const Fn<std::string()> & captures);

// "a, b, and 3 more"
std::string list_skipped(std::span<const std::string> items, size_t max);

}  // namespace cex
