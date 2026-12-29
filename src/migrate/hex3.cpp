#include "../base/json.hpp"
#include "../base/paths.hpp"
#include "../text/pipeline.hpp"
#include "../text/unicode.hpp"
#include "../text/vocabulary.hpp"
#include "readers.hpp"

#include <algorithm>
#include <cerrno>
#include <ranges>
#include <sys/stat.h>

namespace cex {
namespace {

using json::Value;
using Text = std::optional<std::string>;

constexpr size_t kMaxSettings = 1 << 20, kMaxHistory = 64 << 20, kMaxModes = 64, kMaxRules = 512, kMaxTransforms = 32, kMaxSkipped = 32;

void skip(std::vector<std::string> & list, std::string item) {
    if (list.size() < kMaxSkipped && !std::ranges::contains(list, item)) list.push_back(std::move(item));
}
std::string quoted(std::string_view s) { return std::format("'{}'", one_line(s, 48)); }
bool        is_null(const Value & v) { return std::holds_alternative<std::nullptr_t>(v.v); }

// --- Single settings ---

Text flag(const Value & v) { return v.boolean() ? Text(*v.boolean() ? "1" : "0") : Text(); }
Text not_flag(const Value & v) { return v.boolean() ? Text(*v.boolean() ? "0" : "1") : Text(); }
Text number(const Value & v) { return v.number() ? Text(std::format("{}", *v.number())) : Text(); }
Text hud_gap(const Value & v) { return v.number() ? Text(std::format("{}", std::min<double>(*v.number(), kMaxHudGap))) : Text(); }

// The texts of Hex 3 changed from version to version, so a part of the text decides.
struct Match {
    std::string_view part, ours;
};
template <size_t N> Text first_match(const Value & v, const Match (&list)[N]) {
    const std::string text = v.string() ? lower(*v.string()) : std::string();
    for (const auto & [part, ours] : list)
        if (!text.empty() && text.contains(part)) return std::string(ours);
    return {};
}
Text other_audio(const Value & v) { return first_match(v, { { "duck", "duck" }, { "mute", "mute" }, { "pause", "pause" }, { "none", "nothing" }, { "nothing", "nothing" } }); }
Text device(const Value & v) { return first_match(v, { { "cpu", "cpu" }, { "gpu", "metal" }, { "metal", "metal" }, { "", "auto" } }); }
Text retention(const Value & v) {
    return first_match(v, { { "forever", "forever" }, { "keep", "forever" }, { "30", "30d" }, { "month", "30d" }, { "7", "7d" }, { "week", "7d" }, { "24", "24h" }, { "day", "24h" }, { "off", "off" }, { "none", "off" }, { "never", "off" } });
}

constexpr struct {
    std::string_view theirs, ours;
    Text (*convert)(const Value &);
} kValues[] = {
    { "clean_up_what_i_say", "cleanup_enabled", flag },
    { "commands_enabled", "commands_enabled", flag },
    { "typing_wpm", "typing_wpm", number },
    { "avoid_bluetooth_microphone", "avoid_bt_hfp", flag },
    { "keep_recordings", "save_audio", flag },
    { "screen_vocabulary", "screen_vocab_enabled", flag },
    { "release_microphone_while_idle", "keep_mic_open", not_flag },
    { "show_dock_icon", "show_dock_icon", flag },
    { "hide_menu_bar_icon", "hide_menu_bar_icon", flag },
    { "recording_audio_behavior", "while_dictating_media", other_audio },
    { "history_retention", "history_retention", retention },
    { "transcription_device", "compute_device", device },
};

// Hex 3 moved its settings between groups from version to version, so a name counts at any depth.
template <class F> bool any_object(const Value & v, F && f) {
    if (const auto * list = v.array()) return std::ranges::any_of(*list, [&](const Value & item) { return any_object(item, f); });
    const auto * object = v.object();
    return object && (f(v) || std::ranges::any_of(*object, [&](const auto & member) { return any_object(member.second, f); }));
}
const Value * find_deep(const Value & root, std::string_view name) {
    const Value * found = nullptr;
    any_object(root, [&](const Value & object) { return (found = object.find(name)) != nullptr; });
    return found;
}

// --- Rules for words ---

void add_word_rule(std::vector<Replacement> & rules, std::string_view find, std::string_view with) {
    if (!trim(with).empty()) rules.push_back({ std::string(trim(find)), std::string(trim(with)) });
}
// ["OpenCode", { "term": "Parakeet", "sounds_like": ["para keet"] }]
void add_terms(std::vector<Term> & terms, const Value & list) {
    if (!list.array()) return;
    for (const Value & item : *list.array()) {
        Term t{ .term = std::string(item.string() ? *item.string() : item.str("term")) };
        for (const Value & sound : item.list(item.find("sounds_like") ? "sounds_like" : "soundsLike"))
            if (sound.string()) t.sounds_like.push_back(*sound.string());
        merge_terms(terms, { &t, 1 });
    }
}
// A mode of Cex has no terms of its own, but its rules do the same: "opencode", "open code", and "open coat" become "OpenCode".
void add_vocabulary(std::vector<Replacement> & rules, const Value & list) {
    std::vector<Term> terms;
    add_terms(terms, list);
    for (const Term & t : terms) {
        const auto low = lower(t.term), spoken = lower(join(spoken_parts(t.term), " "));
        if (low != t.term) add_word_rule(rules, low, t.term);
        if (spoken != low) add_word_rule(rules, spoken, t.term);
        for (const auto & sound : t.sounds_like) add_word_rule(rules, sound, t.term);
    }
}
// A rule without an output deletes the words.
void add_replacements(std::vector<Replacement> & rules, const Value & mode) {
    for (const Value & r : mode.list("replacements")) {
        const Value *find = r.find("matched_phrase"), *with = r.find("output");
        if (find && with && find->string() && with->string()) rules.push_back({ std::string(trim(*find->string())), std::string(trim(*with->string())) });
    }
}

// --- Modes ---

std::string transforms(const Value & mode, std::vector<std::string> & unknown) {
    constexpr auto           good = [](char c) { return is_alnum(c) || c == '.' || c == '_' || c == '-'; };
    std::vector<std::string> ids;
    for (const Value & v : mode.list("transformations")) {
        const std::string id(v.string() ? trim(*v.string()) : "");
        if (id.empty()) continue;
        if (id.size() > 64 || id == "none" || id == "off" || !std::ranges::all_of(id, good)) skip(unknown, "transformation " + quoted(id));
        else if (!std::ranges::contains(ids, id) && ids.size() < kMaxTransforms) ids.push_back(id);
    }
    return join(ids, ",");
}
void note_unknown(const Value & mode, std::vector<std::string> & unknown) {
    if (const Value * p = mode.find("post_processing"); p && p->flag("enabled")) skip(unknown, "post_processing");
    if (const Value * s = mode.find("speech"); s && !is_null(*s)) skip(unknown, "speech");
    for (const char * name : { "neutral_voice", "prompt_rewrite" })
        if (mode.flag(name)) skip(unknown, name);
}
// The same name always gives the same id, so a second import finds the mode again.
std::string mode_id(std::string_view name) {
    uint64_t hash = 0xCBF29CE484222325;
    for (const char c : lower(name)) hash = (hash ^ static_cast<unsigned char>(c)) * 0x100000001B3;
    return std::format("hex3-{:016x}", hash);
}

void add_default_mode(HexData & to, const Value & v) {
    std::vector<std::string> unknown;
    add_replacements(to.replacements, v);
    note_unknown(v, unknown);
    if (const auto ids = transforms(v, unknown); !ids.empty()) add_value(to, "dictation_transform", ids);
    for (const auto & item : unknown) skip(to.skipped, "Global: " + item);
}
void add_mode(HexData & to, const Value & v) {
    if (!v.object()) return skip(to.skipped, "malformed mode entry");
    Mode m;
    m.name = trim(cut(join(split_words(v.str("name")), " "), 128));
    if (m.name.empty()) return skip(to.skipped, "unnamed mode");
    if (std::ranges::any_of(to.modes, [&](const Mode & other) { return equal_folded(other.name, m.name); })) return;
    if (to.modes.size() >= kMaxModes) return skip(to.skipped, std::format("mode '{}' (limit {})", m.name, kMaxModes));
    m.id = mode_id(m.name);

    std::vector<std::string> unknown;
    note_unknown(v, unknown);
    // In Hex 3 a mode without transformations does not use those of the default mode.
    m.transform = transforms(v, unknown);
    if (m.transform.empty()) m.transform = "none";
    for (const Value & app : v.list("applications")) {
        std::string_view name = app.string() ? trim(*app.string()) : "";
        if (name.size() > 4 && ends_ascii(name, ".app")) name = trim(name.substr(0, name.size() - 4));
        const bool known = std::ranges::any_of(m.apps, [&](const auto & other) { return equal_folded(other, name); });
        if (!name.empty() && !known && m.apps.size() < kMaxRules) m.apps.emplace_back(name);
    }
    for (const Value & site : v.list("browser_hosts")) {
        const std::string_view name = site.string() ? trim(*site.string()) : "";
        const std::string      host = host_of(name.starts_with("*.") ? name.substr(1) : name);  // ".example.com" matches all parts of a domain.
        if (name.empty() || m.hosts.size() >= kMaxRules) continue;
        if (host.empty()) skip(unknown, "site " + quoted(name));
        else if (!std::ranges::contains(m.hosts, host)) m.hosts.push_back(host);
    }
    add_replacements(m.replacements, v);
    if (const Value * words = v.find("vocabulary")) add_vocabulary(m.replacements, *words);
    keep_first(m.replacements);
    for (const auto & item : unknown) skip(to.skipped, std::format("mode '{}': {}", m.name, item));
    to.modes.push_back(std::move(m));
}
void add_modes(HexData & to, const Value & processing) {
    if (is_null(processing)) return;
    if (!processing.object()) return skip(to.skipped, "dictation_processing");
    if (const Value * v = processing.find("default_mode")) add_default_mode(to, *v);
    const Value * modes = processing.find("modes");
    if (modes && modes->array())
        for (const Value & v : *modes->array()) add_mode(to, v);
    else if (modes && !is_null(*modes)) skip(to.skipped, "dictation_processing.modes");
}

// --- Shortcuts ---

// Hex 3 stores the number of the key. Other systems, and names without a number, have the number 0 and a label.
std::optional<KeyCode> parse_key(const Value & v) {
    const Value *code = v.find("code"), *label = v.find("label");
    if (!code || !code->number() || (label && !label->string())) return {};
    const double number = *code->number();
    if (number < 0 || number > 255 || number != static_cast<int>(number)) return {};
    const std::string text(label ? trim(*label->string()) : "");
    if (number > 0 || count_chars(text) == 1) return static_cast<KeyCode>(number);  // The key 0 is "A", with any letter on it.

    constexpr std::pair<std::string_view, KeyCode> kLabels[] = {
        { "mic", key::microphone }, { "microphone", key::microphone }, { "enter", key::enter }, { "return", key::enter }, { "backspace", key::backspace }, { "delete", 117 }, { "forwarddelete", 117 },
        { "forward delete", 117 }, { "f16", 106 }, { "f17", 64 }, { "f18", 79 }, { "f19", 80 }, { "f20", 90 }, { "help", 114 }, { "home", key::home }, { "pageup", key::page_up },
        { "page up", key::page_up }, { "end", key::end }, { "pagedown", key::page_down }, { "page down", key::page_down },
    };
    for (const auto & [name, key] : kLabels)
        if (equal_ascii(name, text)) return key;
    for (KeyCode key = 0; key < 128; ++key)
        if (const auto name = key_name(key); !name.starts_with("Key") && equal_ascii(name, text)) return key;
    return {};
}
Side * side_of(Binding & b, std::string_view modifier) { return modifier == "control" ? &b.ctrl : modifier == "option" ? &b.opt : modifier == "shift" ? &b.shift : modifier == "command" ? &b.cmd : nullptr; }

// { "modifier": "option", "side": "left" }
bool add_modifier(Binding & b, const Value & v) {
    const std::string name = v.str("modifier"), side = v.str("side", "any");
    if (const Value * s = v.find("side"); s && !s->string() && !is_null(*s)) return false;
    if (name == "fn") return side == "any" && !std::exchange(b.fn, true);
    Side *     to  = side_of(b, name);
    const auto add = side == "left" ? Side::left : side == "right" ? Side::right : side == "any" ? Side::any : Side::off;
    if (!to || add == Side::off) return false;
    if (*to == Side::off) return *to = add, true;
    const bool both = (*to == Side::left && add == Side::right) || (*to == Side::right && add == Side::left);
    return both ? *to = Side::both, true : false;
}
// The older form: { "option": "right", "command": true, "shift": null, "function": false }
bool add_old_modifiers(Binding & b, const Value & v) {
    constexpr std::pair<std::string_view, Side> kSides[] = { { "left", Side::left }, { "right", Side::right }, { "either", Side::any }, { "any", Side::any }, { "both", Side::both } };
    if (!v.object()) return false;
    for (const auto & [name, value] : *v.object()) {
        const bool * on = value.boolean();
        Side *       to = side_of(b, name);
        if (name == "function") {
            if (!on) return false;
            b.fn = *on;
        } else if (to && value.string()) {
            const auto side = std::ranges::find(kSides, *value.string(), &std::pair<std::string_view, Side>::first);
            if (side == std::end(kSides)) return false;
            *to = side->second;
        } else if (to) {
            if (!on && !is_null(value)) return false;
            *to = on && *on ? Side::any : Side::off;
        }
    }
    return true;
}
std::optional<Binding> parse_shortcut(const Value & v, Press press) {
    Binding       b{ .press = press };
    const Value * keys = v.find("keys");
    if (keys) {
        if (!keys->array()) return {};
        for (const Value & k : *keys->array()) {
            const bool modifier = k.find("modifier"), key = k.find("code");
            if (modifier == key || (key && b.key)) return {};
            if (modifier ? !add_modifier(b, k) : !(b.key = parse_key(k))) return {};
        }
    } else {
        const Value *modifiers = v.find("modifiers"), *key = v.find("key");
        if ((!modifiers && !key) || (modifiers && !add_old_modifiers(b, *modifiers))) return {};
        if (key && !is_null(*key) && !(b.key = parse_key(*key))) return {};
    }
    if (b.key == key::escape || b.key == key::chord_breaker) return {};
    return Binding::parse(b.text());  // Not each group of keys is a shortcut.
}
// [{ "binding": { "keys": [...] }, "mode": "tap" }]. The page of Hex 3 can also keep a row without keys.
void add_more_shortcuts(HexData & to, const Value & list) {
    constexpr std::pair<std::string_view, Press> kWays[] = { { "hold_or_double_tap", Press::hold_or_double }, { "hold", Press::hold }, { "tap", Press::tap }, { "double_tap", Press::double_tap } };
    if (!list.array()) return is_null(list) ? void() : skip(to.skipped, "extra_dictation_hotkeys");
    for (const auto & [i, row] : std::views::zip(std::views::iota(0), *list.array())) {
        const Value *mode = row.find("mode"), *keys = row.find("binding");
        const auto   name = mode && !is_null(*mode) ? lower_ascii(trim(row.str("mode"))) : "hold_or_double_tap";
        const auto   way  = std::ranges::find(kWays, name, &std::pair<std::string_view, Press>::first);
        const bool   good = row.object() && way != std::end(kWays);
        if (good && (!keys || is_null(*keys))) continue;
        if (const auto b = good ? parse_shortcut(*keys, way->second) : std::nullopt) to.shortcuts.push_back(*b);
        else skip(to.skipped, std::format("extra_dictation_hotkeys[{}]", i));
        if (!trim(row.str("dictation_mode")).empty()) skip(to.skipped, "extra_dictation_hotkeys.dictation_mode");
    }
}

void add_shortcuts(HexData & to, const Value & root) {
    const Value * way    = root.find("shortcut_mode");
    const Text    name   = way && way->string() ? Text(lower_ascii(trim(*way->string()))) : Text();
    const bool    toggle = name == "toggle", known = toggle || name == "hold";
    if (way && !known && !is_null(*way)) skip(to.skipped, "shortcut_mode");
    const Press press = toggle ? Press::tap : !root.flag("double_tap_lock", true) ? Press::hold : root.flag("double_tap_only") ? Press::double_tap : Press::hold_or_double;
    const auto  is_flag = [&](std::string_view key) { const Value * v = root.find(key); return v && v->boolean(); };

    if (const Value * v = root.find("dictation_hotkey")) {
        const auto b = parse_shortcut(*v, press);
        if (!b || !add_value(to, "hotkey", b->text())) skip(to.skipped, "dictation_hotkey");
    } else if (!to.values.contains("hotkey") && (known || is_flag("double_tap_lock") || is_flag("double_tap_only"))) {
        to.press = press;
    }
    if (const Value * v = root.find("paste_last_hotkey")) {
        const auto b = is_null(*v) ? std::nullopt : parse_shortcut(*v, Press::tap);
        if (!(b || is_null(*v)) || !add_value(to, "paste_last_hotkey", b ? b->text() : "none")) skip(to.skipped, "paste_last_hotkey");
    }
    if (const Value * v = root.find("extra_dictation_hotkeys")) add_more_shortcuts(to, *v);
}

// --- Routes for annotations ---

// Reads only these names. The same group can contain the keys of services, and they stay in Hex.
void add_routes(HexData & to, const Value & v) {
    if (!v.object() || to.routes) return;
    auto &     routes = to.routes.emplace();
    const auto get    = [&](std::string_view a, std::string_view b) { const Value * found = v.find(a); return found ? found : v.find(b); };
    if (const Value * a = get("autoSend", "auto_send"); a && a->string()) routes.auto_send = parse_name<router::AutoSend>(*a->string());
    if (const Value * s = get("smartRouting", "smart_routing"); s && s->boolean()) routes.smart = *s->boolean();
    constexpr std::pair<const char *, router::Scope> kLists[] = { { "sites", router::Scope::site }, { "apps", router::Scope::app }, { "terminals", router::Scope::folder } };
    for (const auto & [name, scope] : kLists) {
        const Value * list = v.find(name);
        if (!list || !list->object()) continue;
        for (size_t n = 0; const auto & [place, target] : *list->object())
            if (target.string() && !trim(place).empty() && !trim(*target.string()).empty() && n++ < kMaxRules) routes.rules.emplace_back(scope, trim(place), trim(*target.string()));
    }
}

// --- Files ---

// No value for a missing file. The error is the text for the user.
Result<std::optional<Value>> read_json(const std::string & folder, std::string_view name, size_t max) {
    const std::string path = std::format("{}/{}", folder, name);
    struct stat       st{};
    if (::stat(path.c_str(), &st) != 0 && errno == ENOENT) return std::nullopt;
    if (st.st_size > static_cast<off_t>(max)) return fail("Hex {} exceeds {} MiB limit", name, max >> 20);
    const auto text = S_ISREG(st.st_mode) ? read_file(path, max) : fail("not a file");
    if (!text) return fail("could not read Hex {}", name);
    if (!valid_utf8(*text)) return fail("Hex {} is not valid UTF-8", name);
    return json::parse(*text).value_or(Value{});
}

void add_settings(HexData & to, Value root) {
    // The names in these groups are not global.
    auto &     members = std::get<json::Object>(root.v);
    json::Object special;
    for (const char * name : { "dictation_processing", "dictation_hotkey", "extra_dictation_hotkeys", "paste_last_hotkey", "shortcut_mode", "double_tap_lock", "double_tap_only" })
        if (auto node = members.extract(std::string(name))) special.insert(std::move(node));
    const Value * labs = root.find("labs");
    // Hex 3 keeps these shortcuts when the user switches them off.
    if (labs && !labs->flag("more_dictation_shortcuts", true)) special["extra_dictation_hotkeys"] = {};
    const Value own{ std::move(special) };

    const auto add = [&](const Value * v, std::string_view ours, Text (*convert)(const Value &)) {
        if (const Text text = v ? convert(*v) : Text()) add_value(to, ours, *text);
    };
    for (const auto & [theirs, ours, convert] : kValues) add(find_deep(root, theirs), ours, convert);
    if (labs) add(labs->find("hud_height"), "labs_hud_height", flag), add(labs->find("hud_bottom_gap"), "labs_hud_bottom_gap", hud_gap);
    if (const Value * on = find_deep(root, "sound_effects"); on && on->boolean()) {
        const Value * theme = find_deep(root, "sound_theme");
        if (!*on->boolean()) add_value(to, "sfx_preset", "off");
        else if (!theme || !theme->string() || !add_value(to, "sfx_preset", *theme->string())) add_value(to, "sfx_preset", "thock");
    }
    if (const Value * v = find_deep(root, "indicator_position"); v && v->string()) {
        const std::string where = lower_ascii(trim(*v->string()));
        if (where == "hidden") add_value(to, "hud_visible", "0");
        if (where == "top" || where == "bottom") add_value(to, "hud_visible", "1"), add_value(to, "anchor", where);
    }
    if (const Value * v = root.find("meetings")) {
        const Value * calendar = v->find("calendar");
        add_value(to, "meetings_retention", v->str("retention"));
        add(v->find("show_recording_indicator"), "meetings_indicator", flag);
        add(calendar ? calendar->find("remind") : nullptr, "meetings_reminder", flag);
    }
    if (const Value * v = find_deep(root, "capture"))
        if (const Value * routing = v->find("routing")) add_routes(to, *routing);

    add_shortcuts(to, own);
    if (const Value * v = own.find("dictation_processing")) add_modes(to, *v);
    any_object(root, [&](const Value & object) {
        const Value *find = object.find("matched_phrase"), *with = object.find("output");
        if (find && with && find->string() && with->string()) add_word_rule(to.replacements, *find->string(), *with->string());
        return false;
    });
    if (const Value * v = find_deep(root, "vocabulary")) add_terms(to.vocabulary, *v);
    if (const Value * v = own.find("dictation_processing"))
        if (const Value * mode = v->find("default_mode"))
            if (const Value * words = mode->find("vocabulary")) add_terms(to.vocabulary, *words);
}

// Null and a missing member are the same. A value of another type is an error.
bool get(const Value & v, std::string_view name, std::string_view & out) {
    const Value * f = v.find(name);
    if (!f || is_null(*f)) return true;
    return f->string() ? out = *f->string(), true : false;
}
bool get(const Value & v, std::string_view name, uint32_t & out) {
    const Value * f = v.find(name);
    if (!f || is_null(*f)) return true;
    const double * n = f->number();
    return n && *n >= 0 && *n <= UINT32_MAX && *n == std::floor(*n) ? out = static_cast<uint32_t>(*n), true : false;
}
Result<> add_history(HexData & to, const Value & root) {
    if (!root.object()) return fail("incomplete or malformed JSON object");
    if (!root.find("entries") || !root.find("entries")->array()) return fail("missing entries array");
    const auto keep = [&](std::string_view s) { return std::string_view(to.texts.emplace_back(s)); };
    for (const Value & v : root.list("entries")) {
        if (!v.object()) return fail("entries array contains a non-object element");
        Entry         e{ .created_ms = v.num("timestamp_ms") };
        const Value * cancelled = v.find("cancelled");
        const bool    good      = get(v, "raw_text", e.raw) && get(v, "final_text", e.text) && get(v, "application", e.app) && get(v, "model", e.model) && get(v, "audio_ms", e.audio_ms) &&
                          get(v, "inference_ms", e.asr_ms) && (!cancelled || cancelled->boolean() || is_null(*cancelled));
        if (!good || e.created_ms <= 0) return fail("malformed history entry");
        if (trim(e.text).empty()) e.text = e.raw;
        if (trim(e.text).empty()) ++to.empty;
        else if (v.flag("cancelled")) ++to.cancelled;
        else to.history.push_back({ .created_ms = e.created_ms, .audio_ms = e.audio_ms, .asr_ms = e.asr_ms, .text = keep(e.text), .app = keep(e.app), .raw = keep(e.raw), .model = keep(e.model) });
    }
    return {};
}

}  // namespace

void read_hex3(HexData & to, const std::string & folder) {
    if (auto settings = read_json(folder, "settings.json", kMaxSettings); !settings) {
        to.has_settings = true, to.settings_error = settings.error().message;
    } else if (*settings) {
        to.has_settings = true;
        if ((*settings)->object()) add_settings(to, std::move(**settings));
        else to.settings_error = "Hex settings.json is not a valid complete JSON object";
    }
    if (const auto history = read_json(folder, "history.json", kMaxHistory); !history) {
        to.has_history = true, to.history_error = history.error().message;
    } else if (*history) {
        const size_t before = to.history.size();
        to.has_history      = true;
        if (const auto ok = add_history(to, **history); !ok) to.history.resize(before), to.history_error = "invalid Hex history.json: " + ok.error().message;
    }
}

}  // namespace cex
