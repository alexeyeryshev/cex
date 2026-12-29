#include "library.hpp"

#include "../base/files.hpp"
#include "../base/paths.hpp"

#include <algorithm>
#include <copyfile.h>
#include <fcntl.h>
#include <ranges>
#include <sys/file.h>
#include <unistd.h>

namespace cex {
namespace {

constexpr size_t  kMaxText  = 256 << 20;
constexpr int64_t kMaxAudio = int64_t{ 2 } << 30;

constexpr bool active(MeetingStatus s) { return s <= MeetingStatus::transcribing; }

// The process that writes a meeting holds a lock on this file. A crash releases the lock.
bool has_writer(const std::string & folder) {
    const Fd file(::open((folder + "/.writer").c_str(), O_RDONLY | O_CLOEXEC));
    return file && ::flock(file.fd, LOCK_SH | LOCK_NB) != 0;
}

// The manifest gets the length at the end of the recording. Until then, the files tell it: they are always complete.
void measure(Meeting & m) {
    for (const auto t : kMeetingTracks) {
        auto & track = m.track(t);
        if (const auto file = file_info(m.folder + '/' + file_name(track.file)); file && track.samples == 0) track.samples = std::max<int64_t>(0, file->size - 44) / 2;
    }
    if (const auto longest = std::max(m.system.samples, m.microphone.samples); longest && !m.duration_ms) m.duration_ms = longest * 1000 / m.system.sample_rate;
}

// Corrects the status after a crash. It does not change the files, because this process can be a reader only.
void recover(Meeting & m, bool finished) {
    if (const auto note = read_file(m.folder + "/transcript.error", 1 << 16); note && !trim(*note).empty()) m.warning = trim(*note);
    if (!finished && m.status <= MeetingStatus::complete) m.status = MeetingStatus::interrupted;
    if (finished && (m.status == MeetingStatus::transcribing || m.status > MeetingStatus::complete)) m.status = MeetingStatus::complete, m.error.clear();
}

// A part of a file name: at most 64 bytes, without the characters that the Finder or other systems refuse.
std::string safe_name(std::string_view text) {
    std::string out;
    for (const char c : text) {
        if (static_cast<unsigned char>(c) >= 0x20 && !std::string_view("/\\:*?\"<>|").contains(c)) out += c;
        else if (!out.empty() && out.back() != '-') out += '-';
    }
    return std::string(trim(cut(out, 64)));
}

Result<> write_transcript(const Meeting & m, std::span<const MeetingLine> lines) {
    std::string rows, text = std::format("# {}\n\n", m.shown_title());
    for (const auto & line : lines) {
        rows += line_row(line);
        text += std::format("**{} {}**  {}\n", meeting_time(line.start_ms), m.label(line), trim(line.text));
    }
    // The rows are the sign that the meeting is finished, so they come last.
    if (const auto ok = write_file(m.folder + "/transcript.md", text); !ok) return ok;
    return write_file(m.folder + "/transcript.ndjson", rows);
}

Result<> write_export(Meeting & m, std::span<const MeetingLine> lines, const std::string & folder, bool descriptive) {
    if (!make_folders(folder)) return fail("could not create export folder {}", folder);
    const std::string date = date_label(m.created_at_ms, m.utc_offset()), id = safe_name(m.id), title = safe_name(m.shown_title());
    const std::string path = std::format("{}/{}.md", folder, descriptive ? std::format("{} - {} ({})", date, title.empty() ? "Meeting" : title, id) : date + '-' + id);
    if (const auto ok = write_file(path, meeting_document(m, lines), 0644); !ok) return ok;
    m.export_path = path;
    m.export_error.clear();
    return {};
}

bool copy_plain_file(const std::string & from, const std::string & to) {
    const auto info = file_info(from);
    return info && !info->link && !info->folder && info->size <= kMaxAudio && ::copyfile(from.c_str(), to.c_str(), nullptr, COPYFILE_CLONE) == 0;
}

// A file in the folder of the meeting. The manifest can come from another program, so it can hold any text.
bool is_plain_name(std::string_view name) {
    return !name.contains("..") && name.find_first_of(std::string_view("/\\\0", 3)) == std::string_view::npos && !equal_ascii(name, "manifest.json");
}

// Copies one meeting of Hex. The original keeps its exported file, and Cex never deletes the copy because of its age.
Result<> copy_hex_meeting(const std::string & from, const std::string & to, std::vector<std::string> & warnings) {
    if (!copy_plain_file(from + "/manifest.json", to + "/manifest.json")) return fail("no manifest");
    const auto text = read_file(to + "/manifest.json", kMaxText);
    auto       m    = text ? parse_manifest(*text) : std::unexpected(text.error());
    if (!m || m->schema_version != 1) return fail("unknown manifest");
    m->folder            = to;
    m->retention_applies = false;
    m->export_path.clear();
    if (const auto ok = save_manifest(*m); !ok) return ok;

    std::vector<std::string> files{ "transcript.ndjson", "transcript.md",  "transcript.rolling.ndjson", "notes.md",       "chapters.json",
                                    "system.wav",        "microphone.wav", "system.m4a",                "microphone.m4a" };
    for (const auto t : kMeetingTracks) {
        const auto & name = m->track(t).file;
        if (name.empty()) continue;
        if (!is_plain_name(name)) warnings.push_back(std::format("skipping unsafe manifest audio filename '{}'", name));
        else if (!file_info(from + '/' + name)) warnings.push_back(std::format("missing manifest audio file '{}'", name));
        else if (!std::ranges::contains(files, name)) files.push_back(name);
    }
    for (const auto & name : files)
        if (const auto info = file_info(from + '/' + name); info && !copy_plain_file(from + '/' + name, to + '/' + name))
            return warnings.push_back(std::format("{} '{}'", info->link ? "refusing symlinked file" : "failed to copy", name)), fail("not copied");
    return {};
}

}  // namespace

std::string standard_exports() { return data_path("Cex Meetings"); }

MeetingLibrary MeetingLibrary::standard(const Settings & s) {
    return { data_path("meetings"), trim(s.meetings_output_folder).empty() ? standard_exports() : std::string(trim(s.meetings_output_folder)), s.meetings_descriptive_filenames };
}

Result<> save_manifest(const Meeting & m) { return write_file(m.folder + "/manifest.json", to_json(m) + '\n'); }

Result<Meeting> MeetingLibrary::load(const std::string & folder) const {
    const auto text = read_file(folder + "/manifest.json", kMaxText);
    if (!text) return fail("could not read {}/manifest.json", folder);
    auto m = parse_manifest(*text);
    if (!m) return m;
    m->folder           = folder;
    m->in_progress      = active(m->status) && has_writer(folder);
    const bool finished = file_exists(folder + "/transcript.ndjson");
    if (active(m->status)) measure(*m);
    if (!m->in_progress) recover(*m, finished);
    const bool rolling = file_exists(folder + "/transcript.rolling.ndjson");
    m->transcript      = finished && !(rolling && m->in_progress) ? TranscriptKind::finished : rolling ? TranscriptKind::rolling : TranscriptKind::missing;
    return m;
}

std::vector<Meeting> MeetingLibrary::list() const {
    std::vector<Meeting> out;
    for (const auto & f : list_folder(root))
        if (f.folder && !f.name.starts_with('.'))
            if (auto m = load(root + '/' + f.name)) out.push_back(std::move(*m));
    std::ranges::sort(out, std::greater{}, [](const Meeting & m) { return std::pair(m.created_at_ms, std::string_view(m.id)); });
    return out;
}

Result<Meeting> MeetingLibrary::find(std::string_view id) const {
    id = trim(id);
    // The folder has the same name, so a whole id does not need the list.
    if (!id.empty() && !id.starts_with('.') && !id.contains('/'))
        if (auto m = load(root + '/' + std::string(id)); m && m->id == id) return m;
    auto all = list();
    if (all.empty()) return fail("no recorded meetings found");
    if (id.empty() || id == "latest") return std::move(all.front());
    std::erase_if(all, [&](const Meeting & m) { return !m.id.starts_with(id); });
    if (all.empty()) return fail("meeting '{}' not found", id);
    if (all.size() > 1) return fail("ambiguous meeting prefix '{}'", id);
    return std::move(all.front());
}

std::vector<MeetingLine> MeetingLibrary::lines(const Meeting & m) const {
    if (m.transcript == TranscriptKind::missing) return {};
    const bool rolling = m.transcript == TranscriptKind::rolling;
    auto       out     = parse_lines(read_file(m.folder + (rolling ? "/transcript.rolling.ndjson" : "/transcript.ndjson"), kMaxText).value_or(""));
    if (rolling) std::ranges::stable_sort(out, {}, by_time);
    return out;
}

Result<> MeetingLibrary::publish(Meeting & m, std::span<const MeetingLine> lines) const {
    if (const auto ok = write_transcript(m, lines); !ok) return ok;
    m.transcript = TranscriptKind::finished;
    if (!exports.empty())
        if (const auto ok = write_export(m, lines, exports, descriptive_names); !ok) m.export_error = ok.error().message;
    return save_manifest(m);
}

Result<Meeting> MeetingLibrary::change(const std::string & id, const Fn<Result<>(Meeting &, std::vector<MeetingLine> &)> & edit) const {
    auto m = find(id);
    if (!m) return m;
    if (m->in_progress) return fail("Wait until the meeting is finished");
    auto text = lines(*m);
    if (const auto ok = edit(*m, text); !ok) return std::unexpected(ok.error());
    if (m->transcript == TranscriptKind::finished) {
        if (const auto ok = write_transcript(*m, text); !ok) return std::unexpected(ok.error());
        const std::string old = m->export_path;
        if (!old.empty() && write_export(*m, text, folder_of(old), descriptive_names) && real_path(old) != real_path(m->export_path)) remove_file(old);
    }
    if (const auto ok = save_manifest(*m); !ok) return std::unexpected(ok.error());
    return m;
}

Result<Meeting> MeetingLibrary::rename(const std::string & id, std::string_view title) const {
    title = trim(title);
    if (title.empty()) return fail("meeting title cannot be empty");
    return change(id, [&](Meeting & m, auto &) -> Result<> {
        m.title        = title;
        m.title_source = TitleSource::user;
        return {};
    });
}

Result<std::string> MeetingLibrary::name_speaker(const std::string & id, std::string_view speaker, std::string_view name) const {
    const auto clean = clean_speaker_name(name);
    if (clean.empty()) return fail("invalid or reserved speaker name");
    std::string who(speaker);
    const auto  m = change(id, [&](Meeting & meeting, auto &) -> Result<> {
        if (speaker == "new") return who = meeting.add_speaker(clean, NameSource::user), Result<>{};
        if (!id_number(speaker, 's')) return fail("speaker id must be s1..sN or 'new'");
        meeting.name_speaker(speaker, clean, NameSource::user);
        return {};
    });
    return m ? Result<std::string>(who) : std::unexpected(m.error());
}

Result<size_t> MeetingLibrary::delete_turn(const std::string & id, const MeetingTurn & turn) const {
    size_t     count = 0;
    const auto m     = change(id, [&](Meeting & meeting, std::vector<MeetingLine> & all) -> Result<> {
        if (meeting.transcript != TranscriptKind::finished) return fail("only finished meeting transcripts can delete lines");
        count = std::erase_if(all, [&](const MeetingLine & l) { return l.track == turn.track && l.speaker == turn.speaker && l.start_ms >= turn.start_ms && l.end_ms <= turn.end_ms; });
        return {};
    });
    return m ? Result<size_t>(count) : std::unexpected(m.error());
}

Result<> MeetingLibrary::remove(const Meeting & meeting, const Trash & trash, bool exported) const {
    const auto m = load(meeting.folder);
    if (!m) return std::unexpected(m.error());
    if (m->in_progress) return fail("stop the active recording before deleting it");
    if (!trash(m->folder)) return fail("could not move {} to the Trash", m->folder);
    if (exported && extension(m->export_path) == "md" && file_exists(m->export_path)) (void) trash(m->export_path);
    return {};
}

Result<MeetingLibrary::Copied> MeetingLibrary::import_hex(const std::string & from) const {
    Copied out;
    if (real_path(from).empty()) return fail("could not read {}", from);
    if (!make_folders(root)) return fail("could not create {}", root);
    if (real_path(from) == real_path(root)) return out;
    for (const auto & f : list_folder(from)) {
        if ((!f.folder && !f.link) || f.name.starts_with('.')) continue;
        const std::string source = from + '/' + f.name, target = root + '/' + f.name, copy = std::format("{}/.{}.import-{}", root, f.name, ::getpid());
        std::vector<std::string> warnings;
        const bool ok = f.folder && !file_exists(target) && make_folders(copy) && copy_hex_meeting(source, copy, warnings) && ::rename(copy.c_str(), target.c_str()) == 0;
        if (!ok) (void) remove_tree(copy);
        ++(ok ? out.imported : out.skipped);
        for (const auto & w : warnings) out.warnings.push_back(f.name + ": " + w);
    }
    return out;
}

std::vector<Meeting> unfinished_meetings(std::span<const Meeting> meetings, Retention keep, int64_t now) {
    const auto limit = cutoff(keep == Retention::off ? Retention::week : keep, now);
    return meetings | std::views::filter([&](const Meeting & m) {
               return !m.in_progress && m.status == MeetingStatus::interrupted && m.error.empty() && !m.imported && m.retention_applies && !m.audio_removed_at_ms
                   && (!limit || m.created_at_ms > *limit);
           })
         | std::ranges::to<std::vector>();
}
std::vector<Meeting> expired_meetings(std::span<const Meeting> meetings, Retention keep, int64_t now) {
    const auto limit = cutoff(keep == Retention::off ? Retention::week : keep, now);
    return meetings | std::views::filter([&](const Meeting & m) {
               return !m.in_progress && m.status == MeetingStatus::complete && m.retention_applies && limit && m.ended_at_ms.value_or(m.created_at_ms) <= *limit;
           })
         | std::ranges::to<std::vector>();
}

}  // namespace cex
