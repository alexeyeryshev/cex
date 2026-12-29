#include "../base/paths.hpp"
#include "../meetings/library.hpp"
#include "../store/shortcuts.hpp"
#include "../text/unicode.hpp"
#include "../text/vocabulary.hpp"
#include "readers.hpp"

#include <algorithm>
#include <copyfile.h>
#include <unistd.h>
#include <unordered_set>

namespace cex {
namespace {

std::string plural(size_t n, std::string_view one) { return std::format("{} {}{}", n, one, n == 1 ? "" : "s"); }
// Skips what is zero.
std::string count_text(std::initializer_list<std::pair<size_t, std::string_view>> counts) {
    std::vector<std::string> parts;
    for (const auto & [n, what] : counts)
        if (n) parts.push_back(plural(n, what));
    return join(parts, ", ");
}

// Hex often has a shorter time than Cex. The next start would then delete dictations, also the new ones.
bool shorter(std::string_view key, std::string_view value, const Settings & now) {
    const auto is = [&](Retention r) { return parse_name<Retention>(value).value_or(r) <= r; };
    return key == "history_retention" ? is(now.history_retention) : key == "meetings_retention" && is(now.meetings_retention);
}

void add_modes(Settings & s, const HexData & data, Imported & done) {
    static const Mode kUnchanged = Settings{}.dictation_modes.front();
    for (const Mode & m : data.modes) {
        const auto same = std::ranges::find_if(s.dictation_modes, [&](const Mode & old) { return old.id == m.id || equal_folded(old.name, m.name); });
        if (same == s.dictation_modes.end()) {
            if (s.dictation_modes.size() >= 64) {
                done.skipped.push_back(std::format("mode '{}' (limit 64)", m.name));
                continue;
            }
            s.dictation_modes.push_back(m);
            ++done.modes;
        } else if (*same == kUnchanged && m.global && m != kUnchanged) {
            // A mode of Hex 3 can have the name "Global", but it is only for some apps.
            *same = m;
            ++done.modes;
        } else if (same->id == m.id && (same->transform.empty() || same->transform == "none") && m.id.starts_with("hex3-")) {
            same->transform = m.transform;  // An older version could not import it.
        }
    }
}

// Keeps the shortcuts of the user, and adds those with free keys.
void add_shortcuts(Settings & s, const HexData & data, Imported & done) {
    auto &     extra  = s.extra_dictation_hotkeys;
    const auto before = extra;
    std::erase_if(extra, [&](const Binding & b) { return b.conflicts(s.hotkey); });  // The main shortcut can be new.
    for (const Binding & b : data.shortcuts)
        if (extra.size() < kMaxExtraShortcuts && taken_by(s, b, extra_slot(extra.size())).empty()) extra.push_back(b);
    done.settings += extra != before;
}

void change(Settings & s, const HexData & data, Imported & done) {
    for (const auto & [key, value] : data.values)
        if (!shorter(key, value, s) && set_setting(s, key, value)) ++done.settings;
    if (data.press) s.hotkey.press = *data.press, ++done.settings;
    done.hotkey = data.press || data.values.contains("hotkey");
    add_shortcuts(s, data, done);

    const auto add_new = [](auto & list, const auto & more, auto phrase) {
        const size_t                    before = list.size();
        std::unordered_set<std::string> known;
        for (const auto & item : list) known.insert(folded(item.*phrase));
        for (const auto & item : more)
            if (known.insert(folded(item.*phrase)).second) list.push_back(item);
        return list.size() - before;
    };
    done.replacements = add_new(s.replacements, data.replacements, &Replacement::find);
    done.snippets     = add_new(s.snippets, data.snippets, &Snippet::trigger);
    for (const TextCommand & c : data.commands)
        if (std::ranges::none_of(s.personal_commands, [&](const TextCommand & old) { return old.id == c.id || equal_folded(old.trigger, c.trigger); })) s.personal_commands.push_back(c), ++done.commands;
    const auto terms = s.vocabulary;
    merge_terms(s.vocabulary, data.vocabulary);
    done.terms      = s.vocabulary.size() - terms.size();
    done.new_sounds = !done.terms && s.vocabulary != terms;
    remove_doubles(s.replacements, s.vocabulary);  // An older version made rules from the terms.
    add_modes(s, data, done);
}

std::optional<size_t> add_routes(const HexData::Routes & from, const router::State & router) {
    const std::string home   = home_path();
    auto              config = router.config();
    size_t            count  = 0;
    if (from.auto_send) config.auto_send = *from.auto_send;
    if (from.smart) config.smart_routing = *from.smart;
    const auto full = [&](const std::string & path) { return path.starts_with("~/") ? home + path.substr(1) : path; };
    for (const auto & [scope, place, target] : from.rules) {
        const std::string where = scope == router::Scope::folder ? full(place) : scope == router::Scope::site ? router::site_key(place) : place;
        // A rule for the disk or for the home folder catches everything.
        if (scope == router::Scope::folder && (where.size() < 2 || where == "~" || where == home || where == home + "/")) continue;
        count += router::save_rule(config, scope, where, full(target), "");
    }
    return router.save(config) ? std::optional(count) : std::nullopt;
}
// Takes everything from Hex 4 if Cex has no configuration. Else only the rules for new places.
std::optional<size_t> add_routing(const router::Config & from, const router::State & router) {
    using Rules = std::vector<router::Rule>;
    const bool is_new = !router.configured();
    auto       config = is_new ? from : router.config();
    size_t     count  = 0;
    for (Rules router::Config::* const list : { &router::Config::aliases, &router::Config::sites, &router::Config::terminals, &router::Config::apps }) {
        if (is_new) (config.*list).clear();
        for (const router::Rule & r : from.*list)
            if (!std::ranges::contains(config.*list, r.pattern, &router::Rule::pattern)) (config.*list).push_back(r), ++count;
    }
    // Both apps can use one folder, and the file of Hex stays as it is.
    return (!is_new && !count) || router.save(config) ? std::optional(count) : std::nullopt;
}

// Clones a file or a folder, but not over another one. The good name comes last, so a crash leaves no half of a folder.
bool clone(const std::string & from, const std::string & to) {
    const std::string folder = folder_of(to), copy = std::format("{}/.{}.import-{}", folder, file_name(to), ::getpid());
    if (file_info(to) || !make_folders(folder)) return false;
    const bool good = ::copyfile(from.c_str(), copy.c_str(), nullptr, COPYFILE_CLONE | COPYFILE_RECURSIVE) == 0 && ::rename(copy.c_str(), to.c_str()) == 0;
    if (!good) (void)remove_tree(copy);
    return good;
}
size_t Imported::* count_of(std::string_view capture) {
    const std::string kind = file_name(folder_of(capture));
    return kind == "screenshots" ? &Imported::screenshots : kind == "annotations" ? &Imported::annotations : &Imported::recordings;
}
void add_files(const HexData & data, const std::string & home, const std::string & captures, Imported & done) {
    for (const auto & from : data.captures) done.*count_of(from) += clone(from, std::format("{}/{}/{}", captures, file_name(folder_of(from)), file_name(from)));
    done.approval = !data.approval.empty() && clone(data.approval, home + "/transform-trust.json");
    for (const auto & folder : data.meeting_folders)
        if (const auto copied = MeetingLibrary{ .root = home + "/meetings", .exports = {} }.import_hex(folder)) done.meetings += copied->imported;
}

bool is_hex4(const std::string & folder) { return file_exists(folder + "/history.sqlite"); }

}  // namespace

std::vector<std::string> hex_folders() {
    std::vector<std::string> out{ environment("BLOOD_HEX_HOME", home_path(".blood-hex")), environment("HEX_APPLICATION_SUPPORT_DIR", support_path("hex")) };
    std::erase_if(out, [](const std::string & folder) {
        return !is_hex4(folder) && !file_exists(folder + "/settings.json") && !file_exists(folder + "/history.json") && list_folder(folder + "/meetings").empty();
    });
    return out;
}
HexData read_hex(std::span<const std::string> folders) {
    HexData data;
    for (const auto & folder : folders) {
        (is_hex4(folder) ? read_hex4 : read_hex3)(data, folder);
        const auto   meetings = list_folder(folder + "/meetings");
        const auto   count    = std::ranges::count_if(meetings, [&](const FileInfo & f) { return f.folder && file_exists(std::format("{}/meetings/{}/manifest.json", folder, f.name)); });
        if (count) data.meeting_folders.push_back(folder + "/meetings"), data.meetings += static_cast<size_t>(count);
    }
    keep_first(data.replacements);
    remove_doubles(data.replacements, data.vocabulary);  // Hex 4 also stores each term as a rule.
    return data;
}

void keep_first(std::vector<Replacement> & rules) {
    std::unordered_set<std::string> known;
    std::erase_if(rules, [&](const Replacement & r) { return r.find.empty() || !known.insert(folded(r.find)).second; });
}
bool add_value(HexData & to, std::string_view key, std::string_view text) {
    Settings   test;
    const bool good = set_setting(test, key, text).has_value();
    if (good) to.values.try_emplace(std::string(key), *setting_text(test, key));
    return good;
}

Result<Imported> import_hex(const HexData & data, SettingsStore & settings, HistoryStore & history, const Fn<std::string()> & captures) {
    if (!data.settings_error.empty()) return fail("{}", data.settings_error);
    if (!data.history_error.empty() && !data.has_settings) return fail("{}", data.history_error);
    if (!data.has_settings && !data.has_history && !data.meetings) return fail("No Hex 3 settings.json or history.json found");

    Imported done{ .empty = data.empty, .cancelled = data.cancelled, .has_history = data.has_history, .skipped = data.skipped, .history_error = data.history_error };
    if (data.has_settings)
        if (auto saved = settings.update([&](Settings & s) { change(s, data, done); }); !saved) return std::unexpected(saved.error());
    const std::string   folder = captures();
    const router::State router(folder + "/annotation-router");
    if (data.routing) done.routes = add_routing(*data.routing, router), done.hex4 = true;
    else if (data.routes) done.routes = add_routes(*data.routes, router);
    add_files(data, folder_of(settings.path()), folder, done);

    // The recording of a dictation has the id of the dictation in its name, and the ids are new.
    std::deque<std::string> names;
    if (auto made = make_folders(folder_of(history.path())); !made) return std::unexpected(made.error());
    const auto added = history.merge(data.history, [&](Entry & e) {
        const std::string from(e.audio), name = std::format("rec-{}.wav", e.id);
        const auto        info = from.empty() ? std::nullopt : file_info(from);
        e.audio = {}, e.audio_bytes = 0;
        if (!info || info->link || info->folder || !info->name.starts_with("rec-") || !info->name.ends_with(".wav") || !make_folders(history.recordings())) return;
        // A copy on the same disk shares its data with the original and costs no space.
        if (::copyfile(from.c_str(), std::format("{}/{}", history.recordings(), name).c_str(), nullptr, COPYFILE_CLONE) == 0) e.audio = names.emplace_back(name), e.audio_bytes = static_cast<uint64_t>(info->size);
    });
    if (!added) return std::unexpected(added.error());
    done.transcripts = *added;
    done.duplicates  = data.history.size() - *added;
    return done;
}

std::string HexData::summary() const {
    Imported files{ .meetings = meetings };
    for (const auto & from : captures) ++(files.*count_of(from));
    const std::string own = count_text({ { history.size(), "transcript" }, { replacements.size(), "replacement" }, { vocabulary.size(), "vocabulary term" }, { snippets.size(), "snippet" },
                                         { commands.size(), "command" }, { modes.size(), "mode" }, { values.size() + press.has_value() + !shortcuts.empty(), "setting" } });
    return own + (own.empty() || files.files().empty() ? "" : ", ") + files.files();
}
std::string Imported::files() const { return count_text({ { screenshots, "screenshot" }, { recordings, "screen recording" }, { annotations, "annotation" }, { meetings, "meeting" } }); }
std::string Imported::note() const {
    // The settings always count again, so they are news only next to other things.
    const bool  with_settings = (!replacements && !terms) || transcripts || modes || hotkey;
    std::string what = count_text({ { transcripts, "transcript" }, { replacements, "replacement" }, { terms, "vocabulary term" }, { snippets, "snippet" }, { commands, "command" }, { modes, "mode" },
                                    { with_settings ? settings : 0, "setting" }, { hex4 ? routes.value_or(0) : 0, "routing rule" } });
    if (const auto more = files(); !more.empty()) what += (what.empty() ? "" : ", ") + more;
    const size_t      old = skipped_transcripts();
    const std::string more = old ? std::format(" ({} skipped)", old) : "";
    std::string       out = !what.empty() ? std::format("Imported {} from Hex{}.", what, more)
                            : new_sounds  ? std::format("Updated vocabulary from Hex{}.", more)
                            : old         ? std::format("No new items in Hex ({} skipped).", plural(old, "transcript"))
                            : has_history ? "No new items in Hex."
                                          : "No new replacements in Hex.";
    if (!history_error.empty()) out += std::format(" History skipped: {}.", history_error);
    if (!skipped.empty()) out += std::format(" Skipped unsupported: {}.", list_skipped(skipped, 6));
    return out;
}
std::string list_skipped(std::span<const std::string> items, size_t max) {
    const auto  shown = items.first(std::min(items.size(), max));
    std::string out   = join(shown, ", ");
    if (items.size() > shown.size()) out += std::format(", and {} more", items.size() - shown.size());
    return out;
}

}  // namespace cex
