#include "../base/paths.hpp"
#include "../text/unicode.hpp"
#include "../text/vocabulary.hpp"
#include "readers.hpp"

#include <algorithm>
#include <copyfile.h>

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
        } else if (*same == kUnchanged && m != kUnchanged) {
            *same = m;
            ++done.modes;
        } else if (same->id == m.id && (same->transform.empty() || same->transform == "none") && m.id.starts_with("hex3-")) {
            same->transform = m.transform;  // An older version could not import it.
        }
    }
}

void change(Settings & s, const HexData & data, Imported & done) {
    for (const auto & [key, value] : data.values)
        if (!shorter(key, value, s) && set_setting(s, key, value)) ++done.settings;
    if (data.press) s.hotkey.press = *data.press, ++done.settings;
    done.hotkey = data.press || data.values.contains("hotkey");

    const auto add_new = [](auto & list, const auto & more, auto && same) {
        const size_t before = list.size();
        for (const auto & item : more)
            if (std::ranges::none_of(list, [&](const auto & old) { return same(old, item); })) list.push_back(item);
        return list.size() - before;
    };
    done.replacements = add_new(s.replacements, data.replacements, [](const Replacement & a, const Replacement & b) { return equal_folded(a.find, b.find); });
    done.snippets     = add_new(s.snippets, data.snippets, [](const Snippet & a, const Snippet & b) { return equal_folded(a.trigger, b.trigger); });
    done.commands     = add_new(s.personal_commands, data.commands, [](const TextCommand & a, const TextCommand & b) { return a.id == b.id || equal_folded(a.trigger, b.trigger); });
    const size_t terms = s.vocabulary.size();
    merge_terms(s.vocabulary, data.vocabulary);
    done.terms = s.vocabulary.size() - terms;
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

}  // namespace

std::vector<std::string> hex_folders() {
    std::vector<std::string> out;
    if (const auto hex4 = environment("BLOOD_HEX_HOME", home_path(".blood-hex")); file_exists(hex4 + "/history.sqlite")) out.push_back(hex4);
    if (const auto hex3 = environment("HEX_APPLICATION_SUPPORT_DIR", support_path("hex")); file_exists(hex3 + "/settings.json") || file_exists(hex3 + "/history.json")) out.push_back(hex3);
    return out;
}
HexData read_hex(std::span<const std::string> folders) {
    HexData data;
    for (const auto & folder : folders) (file_exists(folder + "/history.sqlite") ? read_hex4 : read_hex3)(data, folder);
    return data;
}

void add_rule(std::vector<Replacement> & rules, Replacement rule) {
    if (!rule.find.empty() && std::ranges::none_of(rules, [&](const Replacement & old) { return equal_folded(old.find, rule.find); })) rules.push_back(std::move(rule));
}
bool add_value(HexData & to, std::string_view key, std::string_view text) {
    Settings   test;
    const bool good = set_setting(test, key, text).has_value();
    if (good) to.values.try_emplace(std::string(key), *setting_text(test, key));
    return good;
}

Result<Imported> import_hex(const HexData & data, SettingsStore & settings, HistoryStore & history, const router::State & router) {
    if (!data.settings_error.empty()) return fail("{}", data.settings_error);
    if (!data.history_error.empty() && !data.has_settings) return fail("{}", data.history_error);
    if (!data.has_settings && !data.has_history) return fail("No Hex 3 settings.json or history.json found");

    Imported done{ .empty = data.empty, .cancelled = data.cancelled, .has_history = data.has_history, .skipped = data.skipped, .history_error = data.history_error };
    if (data.has_settings)
        if (auto saved = settings.update([&](Settings & s) { change(s, data, done); }); !saved) return std::unexpected(saved.error());
    if (data.routes) done.routes = add_routes(*data.routes, router);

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
    return count_text({ { history.size(), "transcript" }, { replacements.size(), "replacement" }, { vocabulary.size(), "term" }, { snippets.size(), "snippet" }, { commands.size(), "command" }, { modes.size(), "mode" },
                        { values.size() + press.has_value(), "setting" } });
}
std::string Imported::note() const {
    // The settings always count again, so they are news only next to other things.
    const bool        with_settings = !replacements || transcripts || modes || hotkey;
    const std::string what = count_text({ { transcripts, "transcript" }, { replacements, "replacement" }, { terms, "term" }, { snippets, "snippet" }, { commands, "command" }, { modes, "mode" }, { with_settings ? settings : 0, "setting" } });
    const size_t      old = skipped_transcripts();
    std::string       out = !what.empty() ? std::format("Imported {} from Hex{}.", what, old ? std::format(" ({} skipped)", old) : "")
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
