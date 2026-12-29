#include "../base/fields.hpp"
#include "../base/paths.hpp"
#include "../text/unicode.hpp"
#include "../text/vocabulary.hpp"
#include "readers.hpp"

#include <algorithm>
#include <copyfile.h>
#include <sqlite3.h>
#include <unistd.h>

namespace cex {
namespace {

// A copy of the database in a folder of its own. SQLite writes next to a database that it opens, and the folder of Hex must
// stay as it is.
class Snapshot : NoCopy {
  public:
    explicit Snapshot(const std::string & database) {
        folder_ = environment("TMPDIR", "/tmp") + "/cex-import-XXXXXX";
        if (!::mkdtemp(folder_.data())) return;
        // Hex can write at the same moment. Then copy again.
        const std::string log = database + "-wal";
        for (int i = 0; i < 5 && !db_; ++i) {
            const auto before = std::pair(stamp(database), stamp(log));
            const bool copied = copy(database, path()) && (!before.second.first || copy(log, path() + "-wal"));
            if (copied && before == std::pair(stamp(database), stamp(log))) (void)::sqlite3_open_v2(path().c_str(), &db_, SQLITE_OPEN_READWRITE, nullptr);
        }
        if (!db_) return;
        ::sqlite3_db_config(db_, SQLITE_DBCONFIG_TRUSTED_SCHEMA, 0, nullptr);
        ::sqlite3_db_config(db_, SQLITE_DBCONFIG_DEFENSIVE, 1, nullptr);
        ::sqlite3_limit(db_, SQLITE_LIMIT_LENGTH, 64 << 20);
    }
    ~Snapshot() {
        ::sqlite3_close(db_);
        (void)remove_tree(folder_);
    }

    // Calls `f` for each row. Returns false for a damaged database.
    template <class F> bool each(const char * sql, F && f) const {
        sqlite3_stmt * query = nullptr;
        if (!db_ || ::sqlite3_prepare_v2(db_, sql, -1, &query, nullptr) != SQLITE_OK) return false;
        const Defer finish([&] { ::sqlite3_finalize(query); });
        int         state;
        while ((state = ::sqlite3_step(query)) == SQLITE_ROW) f(query);
        return state == SQLITE_DONE;
    }

  private:
    [[nodiscard]] std::string path() const { return folder_ + "/history.sqlite"; }
    static std::pair<int64_t, int64_t> stamp(const std::string & file) {
        const auto info = file_info(file);
        return info ? std::pair(info->size, info->modified_ms) : std::pair<int64_t, int64_t>();
    }
    static bool copy(const std::string & from, const std::string & to) {
        const auto info = file_info(from);
        remove_file(to);
        return info && !info->link && !info->folder && ::copyfile(from.c_str(), to.c_str(), nullptr, COPYFILE_CLONE) == 0;
    }

    std::string folder_;
    sqlite3 *   db_ = nullptr;
};

std::string text(sqlite3_stmt * row, int column) {
    const auto * s = reinterpret_cast<const char *>(::sqlite3_column_text(row, column));
    return s ? repair_utf8({ s, static_cast<size_t>(::sqlite3_column_bytes(row, column)) }) : std::string();
}

// --- Settings ---

// Hex protects the separators of its lists with a backslash. "\e" is an empty text.
std::string plain(std::string_view s) {
    constexpr std::string_view codes = "tnr|\\e", chars = "\t\n\r|\\";
    std::string                out;
    for (size_t i = 0; i < s.size(); ++i) {
        const size_t code = s[i] == '\\' && i + 1 < s.size() ? codes.find(s[i + 1]) : codes.npos;
        if (code == codes.npos) out += s[i];
        else if (++i; code < chars.size()) out += chars[code];
    }
    return out;
}
std::vector<std::string> plain_list(std::string_view s) {
    std::vector<std::string> out;
    size_t                   start = 0;
    for (size_t i = 0; i <= s.size(); ++i) {
        if (i < s.size() && s[i] == '\\') ++i;
        else if (i == s.size() || s[i] == '|') {
            if (auto item = plain(s.substr(start, i - start)); !item.empty()) out.push_back(std::move(item));
            start = i + 1;
        }
    }
    return out;
}
// One line for each row, and a tab between the fields.
std::vector<std::vector<std::string_view>> rows(std::string_view s) {
    std::vector<std::vector<std::string_view>> out;
    for (auto line : split(s, '\n')) {
        if (line.ends_with('\r')) line.remove_suffix(1);
        if (!line.empty()) out.push_back(split(line, '\t'));
    }
    return out;
}

void add_modes(HexData & to, std::string_view value) {
    const auto flag = [](std::string_view s) { return s == "1" || s == "true"; };
    for (const auto & f : rows(value)) {
        const auto style = f.size() == 12 || f.size() == 13 ? parse_name<Style>(plain(f[5])) : std::nullopt;
        if (!style || to.modes.size() >= 64) continue;
        Mode m{ .id = plain(f[0]), .name = plain(f[1]), .global = flag(f[2]), .apps = plain_list(f[3]), .hosts = plain_list(f[4]), .style = *style, .cjk_spacing = flag(f[6]), .clean = flag(f[7]), .send = flag(f[8]),
                .model = plain(f[9]), .language = plain(f[10]), .replacements = parse_replacements(plain(f[11])), .transform = f.size() == 13 ? plain(f[12]) : "" };
        if (!m.id.empty() && std::ranges::none_of(to.modes, [&](const Mode & other) { return other.id == m.id || equal_folded(other.name, m.name); })) to.modes.push_back(std::move(m));
    }
}
void add_commands(HexData & to, std::string_view value) {
    for (const auto & f : rows(value))
        if (f.size() == 4 && !plain(f[1]).empty()) to.commands.push_back({ .id = plain(f[0]), .trigger = plain(f[1]), .text = plain(f[2]), .enabled = f[3] != "0" });
}
void add_shortcuts(HexData & to, std::string_view value) {
    for (const auto word : split_words(value))
        if (const auto b = Binding::parse(word)) to.shortcuts.push_back(*b);
}

void add_settings(HexData & to, const std::map<std::string, std::string> & values) {
    for (const auto & [key, value] : values) {
        if (key == "onboarding_done" || key == "first_launch_done" || key == "updater_rollout_bucket" || key == "vocab_v2_hexwords" || key == "replacements") continue;
        else if (key == "meetings_providers" && trim(value).empty()) continue;  // The choices of the user in Cex stay.
        else if (key == "dictation_modes") add_modes(to, value);
        else if (key == "personal_commands") add_commands(to, value);
        else if (key == "snippets") to.snippets.append_range(parse_snippets(value));
        else if (key == "extra_dictation_hotkeys") add_shortcuts(to, value);
        else if (key != "model_path" || file_exists(value)) add_value(to, key, value);
    }
    if (const auto words = values.find("vocab_v2_hexwords"); words != values.end())
        if (const auto terms = parse_hexwords(words->second)) merge_terms(to.vocabulary, *terms);
    if (const auto rules = values.find("replacements"); rules != values.end()) to.replacements.append_range(parse_replacements(rules->second));
}

// --- History ---

// Older versions have fewer columns, so the names decide.
constexpr std::pair<std::string_view, std::string_view Entry::*> kTexts[] = {
    { "final_text", &Entry::text },          { "raw_text", &Entry::raw },          { "app_bundle", &Entry::app },             { "model_name", &Entry::model },
    { "prev_final_text", &Entry::old_text }, { "prev_raw_text", &Entry::old_raw }, { "prev_model_name", &Entry::old_model },
};
constexpr std::pair<std::string_view, uint32_t Entry::*> kNumbers[] = { { "duration_ms", &Entry::audio_ms }, { "asr_ms", &Entry::asr_ms }, { "cleanup_ms", &Entry::cleanup_ms }, { "prev_asr_ms", &Entry::old_asr_ms } };

void add_entry(HexData & to, sqlite3_stmt * row, const std::string & recordings) {
    Entry      e;
    const auto keep = [&](std::string s) { return s.empty() ? std::string_view() : std::string_view(to.texts.emplace_back(std::move(s))); };
    for (int i = 0; i < ::sqlite3_column_count(row); ++i) {
        const std::string_view column = ::sqlite3_column_name(row, i);
        for (const auto & [name, member] : kTexts)
            if (name == column) e.*member = keep(text(row, i));
        for (const auto & [name, member] : kNumbers)
            if (name == column) e.*member = static_cast<uint32_t>(std::clamp<int64_t>(::sqlite3_column_int64(row, i), 0, UINT32_MAX));
        if (column == "created_ms") e.created_ms = ::sqlite3_column_int64(row, i);
        // Only the name of the file counts: the path can point to any place.
        if (column == "audio_path")
            if (const auto name = file_name(text(row, i)); !name.empty()) e.audio = keep(std::format("{}/{}", recordings, name));
    }
    if (trim(e.text).empty()) e.text = e.raw;
    if (e.can_undo() && e.old_raw.empty() && e.old_model.empty()) e.old_raw = e.raw, e.old_model = e.model, e.old_asr_ms = e.asr_ms;  // An older version kept only the text.
    if (trim(e.text).empty() || e.created_ms <= 0) ++to.empty;
    else to.history.push_back(e);
}

// --- Files ---

// The captures are next to the database, or in a folder of the user.
void add_captures(HexData & to, const std::string & folder) {
    constexpr struct {
        std::string_view name;
        bool             folders;
        std::string_view kinds;
    } kFolders[] = { { "screenshots", false, "png jpg jpeg" }, { "screen-recordings", false, "mp4 mov" }, { "annotations", true, "hexannotation scrawl" } };
    for (const auto & [name, folders, kinds] : kFolders)
        for (const FileInfo & f : list_folder(std::format("{}/{}", folder, name)))
            if (!f.link && f.folder == folders && std::ranges::contains(split(kinds, ' '), extension(f.name))) to.captures.push_back(std::format("{}/{}/{}", folder, name, f.name));
    if (const router::State state(folder + "/annotation-router"); state.configured()) to.routing = state.config();
}

}  // namespace

void read_hex4(HexData & to, const std::string & folder) {
    const Snapshot                     hex(folder + "/history.sqlite");
    std::map<std::string, std::string> values;
    to.has_settings = to.has_history = true;
    if (!hex.each("SELECT key, value FROM settings", [&](sqlite3_stmt * row) { values.insert_or_assign(text(row, 0), text(row, 1)); })) to.settings_error = "could not read Hex history.sqlite";
    else add_settings(to, values);
    const std::string own(trim(values["capture_folder"]));
    add_captures(to, own.starts_with('/') ? own : folder);
    if (const auto info = file_info(folder + "/transform-trust.json"); info && !info->link && !info->folder) to.approval = folder + "/transform-trust.json";
    const size_t before = to.history.size();
    if (!hex.each("SELECT * FROM transcripts ORDER BY created_ms, id", [&](sqlite3_stmt * row) { add_entry(to, row, folder + "/recordings"); })) to.history.resize(before), to.history_error = "could not read Hex history.sqlite";
}

}  // namespace cex
