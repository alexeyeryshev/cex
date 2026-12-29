// The meetings on disk.
//
//     const MeetingLibrary library{ .root = data_path("meetings"), .exports = data_path("Cex Meetings") };
//     if (const auto m = library.find("latest")) show(meeting_document(*m, library.lines(*m)));
//
// Another process can change the folders at any time, so each function reads them again. Any thread can call them.
#pragma once
#include "../store/settings.hpp"
#include "format.hpp"

namespace cex {

// Moves a file or a folder to the Trash.
using Trash = Fn<Result<>(const std::string & path)>;

struct MeetingLibrary {
    std::string root;
    std::string exports;                   // The folder for the Markdown files. Empty: no files.
    bool        descriptive_names = true;  // "2026-12-28 - Title (id).md". Else "2026-12-28-id.md".

    static MeetingLibrary standard(const Settings & settings);

    [[nodiscard]] std::vector<Meeting>     list() const;                      // Newest first.
    [[nodiscard]] Result<Meeting>          find(std::string_view id) const;   // An id, the start of an id, or "latest".
    [[nodiscard]] Result<Meeting>          load(const std::string & folder) const;
    [[nodiscard]] std::vector<MeetingLine> lines(const Meeting & m) const;    // In the order of time.

    // These functions change a finished meeting. They also write its transcript and its exported file again.
    Result<Meeting>     rename(const std::string & id, std::string_view title) const;
    // `speaker` is "s1", "s2", …, or "new". The result is the id of the speaker.
    Result<std::string> name_speaker(const std::string & id, std::string_view speaker, std::string_view name) const;
    Result<size_t>      delete_turn(const std::string & id, const MeetingTurn & turn) const;  // The number of lines.
    Result<>            remove(const Meeting & m, const Trash & trash, bool exported = true) const;  // `exported`: also its Markdown file.

    // Writes the transcript, the exported file, and the manifest. An error of the exported file goes to `m.export_error`.
    Result<> publish(Meeting & m, std::span<const MeetingLine> lines) const;

    // Copies the meetings from a folder of Hex, but not a meeting that is here already.
    struct Copied {
        size_t                   imported = 0, skipped = 0;
        std::vector<std::string> warnings;
    };
    Result<Copied> import_hex(const std::string & from) const;

  private:
    Result<Meeting> change(const std::string & id, const Fn<Result<>(Meeting &, std::vector<MeetingLine> &)> & edit) const;
};

Result<> save_manifest(const Meeting & m);
// The folder for the Markdown files until the user selects one.
std::string standard_exports();

// The finished meetings that are older than the setting allows. `Retention::off` counts as one week.
std::vector<Meeting> expired_meetings(std::span<const Meeting> meetings, Retention keep, int64_t now);
// The meetings that a crash or the end of the app cut off, and that can still get a transcript. The setting would delete the
// older ones at once.
std::vector<Meeting> unfinished_meetings(std::span<const Meeting> meetings, Retention keep, int64_t now);

}  // namespace cex
