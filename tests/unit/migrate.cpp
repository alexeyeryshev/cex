#include "check.hpp"

#include "base/paths.hpp"
#include "migrate/hex.hpp"
#include "text/pipeline.hpp"

#include <algorithm>
#include <ranges>
#include <sqlite3.h>
#include <sys/stat.h>

namespace cex {
namespace {

// The folders of Hex and of Cex.
struct Both {
    const TempFolder dir;
    const std::string hex = dir / "hex", cex = dir / "cex";
    SettingsStore    settings{ cex + "/settings.json" };
    HistoryStore     history{ cex + "/history.cexlog", cex + "/recordings" };
    router::State    router{ cex + "/annotation-router" };

    Both() { CHECK(make_folders(hex) && make_folders(cex)); }
    void     put(std::string_view name, std::string_view text) const { CHECK(write_file(std::format("{}/{}", hex, name), text).has_value()); }
    HexData  read() const { return read_hex({ &hex, 1 }); }
    std::string     captures() const { return settings->capture_folder.empty() ? cex : settings->capture_folder; }
    Result<Imported> import(const HexData & data) { return import_hex(data, settings, history, [this] { return captures(); }); }
    Imported         run() {
        const auto done = import(read());
        CHECK(done.has_value());
        return done.value_or(Imported{});
    }
    std::string value(std::string_view key) const { return setting_text(*settings, key).value_or("?"); }
};
HexData hex3(std::string_view settings, std::string_view history = {}) {
    const Both b;
    b.put("settings.json", settings);
    if (!history.empty()) b.put("history.json", history);
    return b.read();
}
std::string value(const HexData & d, std::string_view key) {
    const auto it = d.values.find(key);
    return it == d.values.end() ? "-" : it->second;
}
std::string rules(const std::vector<Replacement> & r) { return replace_all(print_rules(r), "\n", ";"); }
std::string terms(const std::vector<Term> & list) {
    return join(list | std::views::transform([](const Term & t) { return t.sounds_like.empty() ? t.term : std::format("{} [{}]", t.term, join(t.sounds_like, ", ")); }), "; ");
}
std::string slugs(const std::vector<Binding> & list) { return join(list | std::views::transform(&Binding::text), " "); }

// Everything in a folder: names, sizes, times, and contents.
std::string fingerprint(const std::string & folder) {
    std::string out;
    for (const auto & f : list_folder(folder)) {
        const std::string path = std::format("{}/{}", folder, f.name);
        out += std::format("{} {} {}\n", f.name, f.modified_ms, f.folder ? fingerprint(path) : sha256(*read_file(path)));
    }
    return out;
}

// Runs SQL in a new or present database.
void sql(const std::string & path, const std::string & text) {
    sqlite3 * db = nullptr;
    CHECK(::sqlite3_open(path.c_str(), &db) == SQLITE_OK && ::sqlite3_exec(db, text.c_str(), nullptr, nullptr, nullptr) == SQLITE_OK);
    ::sqlite3_close(db);
}
constexpr const char * kTables = "CREATE TABLE settings (key TEXT PRIMARY KEY, value TEXT NOT NULL);"
                                 "CREATE TABLE transcripts (id INTEGER PRIMARY KEY AUTOINCREMENT, created_ms INTEGER NOT NULL, raw_text TEXT NOT NULL, final_text TEXT NOT NULL, app_bundle TEXT NOT NULL, "
                                 "model_name TEXT NOT NULL, duration_ms INTEGER NOT NULL, asr_ms INTEGER NOT NULL, word_count INTEGER NOT NULL);";

}  // namespace

// --- Hex 3 ---------------------------------------------------------------------------------------------------------------

TEST("single settings of Hex 3") {
    const std::pair<const char *, std::vector<std::pair<const char *, const char *>>> cases[] = {
        { R"({"clean_up_what_i_say":false,"group":{"commands_enabled":true,"deeper":[{"typing_wpm":72}]}})", { { "cleanup_enabled", "0" }, { "commands_enabled", "1" }, { "typing_wpm", "72" } } },
        { R"({"avoid_bluetooth_microphone":true,"keep_recordings":true,"screen_vocabulary":false})", { { "avoid_bt_hfp", "1" }, { "save_audio", "1" }, { "screen_vocab_enabled", "0" } } },
        { R"({"typing_wpm":9999999999999999999999999})", { { "typing_wpm", "-" } } },
        { R"({"typing_wpm":"72","clean_up_what_i_say":"yes"})", { { "typing_wpm", "-" }, { "cleanup_enabled", "-" } } },
        { R"({"release_microphone_while_idle":true,"indicator_position":"hidden"})", { { "keep_mic_open", "0" }, { "hud_visible", "0" }, { "anchor", "-" } } },
        { R"({"release_microphone_while_idle":false,"indicator_position":" Top "})", { { "keep_mic_open", "1" }, { "hud_visible", "1" }, { "anchor", "top_center" } } },
        { R"({"indicator_position":"sideways","show_dock_icon":false,"hide_menu_bar_icon":true})", { { "hud_visible", "-" }, { "show_dock_icon", "0" }, { "hide_menu_bar_icon", "1" } } },
        { R"({"recording_audio_behavior":"Duck_Output","transcription_device":"GPU"})", { { "while_dictating_media", "duck" }, { "compute_device", "metal" } } },
        { R"({"recording_audio_behavior":"do_nothing","transcription_device":"best"})", { { "while_dictating_media", "nothing" }, { "compute_device", "auto" } } },
        { R"({"sound_effects":false,"sound_theme":"wood"})", { { "sfx_preset", "off" } } },
        { R"({"sound_effects":true,"sound_theme":"wood"})", { { "sfx_preset", "wood" } } },
        { R"({"sound_effects":true,"sound_theme":"unknown"})", { { "sfx_preset", "thock" } } },
        { R"({"sound_theme":"wood"})", { { "sfx_preset", "-" } } },
        { R"({"history_retention":"30_days","meetings":{"retention":"month"}})", { { "history_retention", "30d" }, { "meetings_retention", "30d" } } },
        { R"({"history_retention":"never","meetings":{"retention":"off"}})", { { "history_retention", "off" }, { "meetings_retention", "-" } } },
        { R"({"group":{"meetings":{"retention":"month"}}})", { { "meetings_retention", "-" } } },
        { R"({"meetings":{"show_recording_indicator":false,"calendar":{"remind":false}}})", { { "meetings_indicator", "0" }, { "meetings_reminder", "0" } } },
        { R"({"meetings":{"calendar":{"connected":true}},"remind":false})", { { "meetings_indicator", "-" }, { "meetings_reminder", "-" } } },
        { R"({"labs":{"hud_height":true,"hud_bottom_gap":120}})", { { "labs_hud_height", "1" }, { "labs_hud_bottom_gap", "120" }, { "hud_height", "-" } } },
        { R"({"labs":{"hud_height":false,"hud_bottom_gap":999}})", { { "labs_hud_height", "0" }, { "labs_hud_bottom_gap", "400" } } },
        { R"({"hud_height":true,"hud_bottom_gap":50,"labs":{"hud_height":26,"hud_bottom_gap":"low"}})", { { "labs_hud_height", "-" }, { "labs_hud_bottom_gap", "-" } } },
        { R"({"labs":{"hud_bottom_gap":-1}})", { { "labs_hud_bottom_gap", "-" } } },
    };
    for (const auto & [json, want] : cases) {
        const HexData d = hex3(json);
        CHECK(d.has_settings && !d.has_history && d.settings_error.empty() && d.skipped.empty());
        for (const auto & [key, text] : want) CHECK_EQ(value(d, key), text);
    }
}
TEST("words and replacements of Hex 3") {
    const HexData words = hex3(R"({"vocabulary":["OpenCode"," dax ",{"term":"opencode","sounds_like":["open coat",42,null,"Open  Coat"],"soundsLike":["ignored"]},{"term":"DotScope","soundsLike":["dot scoop"]},
                                                 {"term":"Beta","sounds_like":null},7,{"term":3},{"term":" "}],
                                   "dictation_processing":{"default_mode":{"vocabulary":[{"term":"BloodHex","sounds_like":["blood hacks"]},{"term":"OpenCode","sounds_like":["open kode"]}]}}})");
    CHECK_EQ(terms(words.vocabulary), "OpenCode [open coat, open kode]; dax; DotScope [dot scoop]; Beta; BloodHex [blood hacks]");
    CHECK(words.replacements.empty() && words.skipped.empty() && words.summary() == "5 vocabulary terms");
    CHECK(hex3(R"({"vocabulary":{"term":"No"}})").vocabulary.empty());
    CHECK_EQ(rules(hex3(R"({"a":[{"output":"OpenCode","matched_phrase":" open code "},{"matched_phrase":"OPEN CODE","output":"no"},{"matched_phrase":"x","output":""},{"matched_phrase":"","output":"y"}]})").replacements), "open code=>OpenCode");
    CHECK_EQ(hex3(R"({"replacements":[{"matched_phrase":"cafe","output":"caf\u00e9 \uD83D\uDE00"}]})").replacements.at(0).with, "café 😀");
}
TEST("the modes of Hex 3") {
    const HexData d = hex3(R"({
        "vocabulary": ["OpenCode"],
        "dictation_processing": {
            "default_mode": {
                "replacements": [{"matched_phrase": "hex three", "output": "Hex 3"}, {"matched_phrase": "um", "output": ""}],
                "vocabulary": [{"term": "BloodHex", "sounds_like": ["blood hacks"]}],
                "transformations": ["no-trailing-punctuation"], "post_processing": {"enabled": false, "prompt": "unused"}, "speech": null, "neutral_voice": false
            },
            "modes": [
                {"name": "Chat", "applications": ["Slack", "com.tinyspeck.slackmacgap", "slack", "  ", "Visual Studio Code.app"],
                 "browser_hosts": ["https://www.Discord.com/channels", "discord.com", "*.slack.com", ""],
                 "replacements": [{"matched_phrase": "okay", "output": "ok"}, {"output": "", "matched_phrase": "uh"}],
                 "vocabulary": [{"term": "ChatOnly", "sounds_like": ["chatty"]}, "dax"], "transformations": ["lowercase", "no-trailing-punctuation", "lowercase"]},
                {"name": "  Mail  ", "transformations": []}
            ]
        }
    })");
    CHECK_EQ(rules(d.replacements), "hex three=>Hex 3;um=>");
    CHECK_EQ(terms(d.vocabulary), "OpenCode; BloodHex [blood hacks]");
    CHECK(value(d, "dictation_transform") == "no-trailing-punctuation" && d.skipped.empty() && d.modes.size() == 2);
    const Mode & chat = d.modes.at(0);
    CHECK(chat.name == "Chat" && !chat.global && chat.id.starts_with("hex3-") && chat.id.size() == 21);
    CHECK_EQ(join(chat.apps, ","), "Slack,com.tinyspeck.slackmacgap,Visual Studio Code");
    CHECK_EQ(join(chat.hosts, ","), "discord.com,.slack.com");
    CHECK_EQ(rules(chat.replacements), "okay=>ok;uh=>;chatonly=>ChatOnly;chat only=>ChatOnly;chatty=>ChatOnly");
    CHECK(chat.transform == "lowercase,no-trailing-punctuation" && d.modes[1].name == "Mail" && d.modes[1].transform == "none");
}
TEST("what Cex cannot take from the modes") {
    std::string raw = R"({"dictation_processing":{"default_mode":{"speech":{}},"modes":[
        {"post_processing":{"enabled":true},"speech":{"model":"parakeet"},"neutral_voice":true,"prompt_rewrite":true,"transformations":["custom-ts","bad id!",123,"none"],
         "browser_hosts":["münchen.example","bad host with space","ftp://nope.example"],"unknown":{"matched_phrase":"leak","output":"no"},"name":"チャット"},
        {"name":"聊天"},{"name":")";
    for (int i = 0; i < 60; ++i) raw += "日";
    raw += R"("},{"name":"   "},"not-an-object",{"name":"チャット","applications":["Dup"]}]}})";
    const HexData d = hex3(raw);
    CHECK(d.replacements.empty() && d.modes.size() == 3 && d.modes[0].id != d.modes[1].id && d.modes[0].transform == "custom-ts" && d.modes[0].hosts == std::vector<std::string>{ "münchen.example" });
    CHECK(d.modes[2].name.size() == 126 && valid_utf8(d.modes[2].name));
    CHECK_EQ(join(d.skipped, "; "), "Global: speech; mode 'チャット': post_processing; mode 'チャット': speech; mode 'チャット': neutral_voice; mode 'チャット': prompt_rewrite; mode 'チャット': transformation 'bad id!'; "
                                    "mode 'チャット': transformation 'none'; mode 'チャット': site 'bad host with space'; mode 'チャット': site 'ftp://nope.example'; unnamed mode; malformed mode entry");
    CHECK(list_skipped(d.skipped, 2).ends_with(", and 9 more") && list_skipped(d.skipped, 99) == join(d.skipped, ", ") && list_skipped({}, 2).empty());
    CHECK_EQ(join(hex3(R"({"dictation_processing":"oops"})").skipped, ";"), "dictation_processing");
    CHECK_EQ(join(hex3(R"({"dictation_processing":{"modes":{}}})").skipped, ";"), "dictation_processing.modes");
    CHECK(hex3(R"({"dictation_processing":{"modes":null}})").skipped.empty() && hex3(R"({"dictation_processing":null})").skipped.empty());
}
TEST("the shortcuts of Hex 3") {
    const std::pair<const char *, const char *> cases[] = {
        { R"({"dictation_hotkey":{"keys":[{"modifier":"control","side":"left"}]}})", "custom:auto:lctrl" },
        { R"({"dictation_hotkey":{"keys":[{"modifier":"control","side":"left"}]},"shortcut_mode":"hold","double_tap_lock":false,"double_tap_only":true})", "custom:lctrl" },
        { R"({"dictation_hotkey":{"keys":[{"modifier":"control","side":"left"}]},"shortcut_mode":" Toggle ","double_tap_lock":false})", "custom:tap:lctrl" },
        { R"({"dictation_hotkey":{"keys":[{"modifier":"control","side":"left"}]},"double_tap_only":true})", "custom:2x:lctrl" },
        { R"({"dictation_hotkey":{"keys":[{"modifier":"option","side":"right"}]},"double_tap_lock":false})", "right-option" },
        { R"({"dictation_hotkey":{"keys":[{"modifier":"option","side":"right"},{"modifier":"option","side":"left"}]},"double_tap_lock":false})", "both-options" },
        { R"({"dictation_hotkey":{"keys":[{"modifier":"fn"}]},"shortcut_mode":"toggle"})", "fn-tap" },
        { R"({"dictation_hotkey":{"keys":[{"modifier":"fn","side":null}]}})", "fn-auto" },
        { R"({"dictation_hotkey":{"keys":[{"code":105,"label":"F13"}]},"double_tap_lock":false})", "custom:F13" },
        { R"({"dictation_hotkey":{"keys":[{"code":80,"label":"F19"}]},"shortcut_mode":"toggle"})", "custom:tap:Key80" },
        { R"({"dictation_hotkey":{"keys":[{"code":0,"label":"Mic"}]},"double_tap_lock":false})", "custom:Key176" },
        { R"({"dictation_hotkey":{"keys":[{"modifier":"control"},{"modifier":"option"},{"code":49,"label":"Space"}]},"double_tap_lock":false})", "custom:ctrl+opt+Space" },
        { R"({"dictation_hotkey":{"keys":[{"modifier":"command"},{"code":0,"label":"Ф"}]},"double_tap_lock":false})", "custom:cmd+A" },
        { R"({"dictation_hotkey":{"keys":[{"modifier":"option"},{"code":0,"label":"space"}]},"double_tap_lock":false})", "custom:opt+Space" },
        { R"({"dictation_hotkey":{"keys":[{"modifier":"option"},{"code":0,"label":"Delete"}]},"double_tap_lock":false})", "custom:opt+Key117" },
        { R"({"dictation_hotkey":{"keys":[{"modifier":"option"},{"code":0,"label":"Backspace"}]},"double_tap_lock":false})", "custom:opt+Key51" },
        { R"({"dictation_hotkey":{"modifiers":{"option":"right","control":false,"shift":null,"function":false},"key":null},"double_tap_lock":false})", "right-option" },
        { R"({"dictation_hotkey":{"modifiers":{"command":true,"shift":"either"},"key":{"code":49,"label":"Space"}},"double_tap_lock":false})", "custom:shift+cmd+Space" },
    };
    for (const auto & [json, want] : cases) {
        const HexData d = hex3(json);
        CHECK_EQ(value(d, "hotkey"), Binding::parse(want)->text());
        CHECK(d.skipped.empty() && !d.press && value(d, "paste_last_hotkey") == "-");
    }
    for (const char * bad : { R"({"keys":[]})", R"({"keys":[{"code":32770,"label":"Mouse 3"}]})", R"({"keys":[{"code":0,"label":"A"}]})", R"({"keys":[{"code":10,"label":"§"}]})", R"({"keys":[{"code":53,"label":"Escape"}]})",
                              R"({"keys":[{"code":68,"label":""}]})", R"({"keys":[{"code":0,"label":"Caps Lock"}]})", R"({"keys":[{"code":0,"label":""}]})", R"({"keys":[{"code":-1,"label":"F13"}]})", R"({"keys":[{"code":105.5}]})",
                              R"({"keys":[{"modifier":"control","side":"left"},{"modifier":"control","side":"left"}]})", R"({"keys":[{"modifier":"control","side":"any"},{"modifier":"control","side":"left"}]})",
                              R"({"keys":[{"modifier":"fn","side":"left"}]})", R"({"keys":[{"modifier":"hyper"}]})", R"({"keys":[{"code":105,"label":"F13"},{"code":107,"label":"F14"}]})", R"({"keys":[{"modifier":"control","code":105}]})",
                              R"({"modifiers":{"option":"middle"}})", R"({"modifiers":{"option":3}})", R"({"modifiers":{"function":"yes"}})", R"({"modifiers":7})", R"({"keys":{}})", R"({})", R"(null)", R"("control+space")" }) {
        const HexData d = hex3(std::format(R"({{"dictation_hotkey":{},"shortcut_mode":"toggle"}})", bad));
        CHECK(value(d, "hotkey") == "-" && !d.press);
        CHECK_EQ(join(d.skipped, ";"), "dictation_hotkey");
    }
    CHECK_EQ(value(hex3(R"({"paste_last_hotkey":{"keys":[{"modifier":"control"},{"modifier":"shift"},{"code":9,"label":"V"}]}})"), "paste_last_hotkey"), "custom:tap:ctrl+shift+V");
    CHECK_EQ(value(hex3(R"({"paste_last_hotkey":null})"), "paste_last_hotkey"), "none");
    // Cex keeps its shortcut if it cannot use the one of Hex.
    for (const char * bad : { R"({"keys":[{"modifier":"option","side":"right"}]})", R"({"keys":[]})", R"({"keys":[{"modifier":"option"},{"code":53,"label":"Escape"}]})", R"("option+shift+v")", "7", "{}" }) {
        Both b;
        b.put("settings.json", std::format(R"({{"paste_last_hotkey":{}}})", bad));
        CHECK_EQ(join(b.run().skipped, ";"), "paste_last_hotkey");
        CHECK_EQ(b.value("paste_last_hotkey"), Binding::paste_last().text());
    }
    CHECK(hex3(R"({"shortcut_mode":"toggle"})").press == Press::tap && hex3(R"({"double_tap_lock":false})").press == Press::hold);
    CHECK(!hex3(R"({"shortcut_mode":"sideways"})").press && hex3(R"({"shortcut_mode":"sideways"})").skipped.size() == 1 && !hex3(R"({"shortcut_mode":null})").press);
    const HexData nested = hex3(R"({"other":{"dictation_hotkey":{"keys":[{"modifier":"control","side":"left"}]},"shortcut_mode":"toggle"}})");
    CHECK(value(nested, "hotkey") == "-" && !nested.press && nested.skipped.empty());
}
TEST("more than one shortcut of Hex 3") {
    // Without a word about the row that has no keys.
    constexpr const char * rows = R"({"dictation_hotkey":{"keys":[{"modifier":"fn"}]},"shortcut_mode":"hold","double_tap_lock":false,"extra_dictation_hotkeys":[
        {"binding":{"keys":[{"modifier":"fn"}]},"mode":"tap"},{"binding":null,"mode":"hold"},{"binding":{"keys":[{"code":119,"label":"End"}]},"mode":"hold_or_double_tap"},
        {"binding":{"keys":[{"code":119,"label":"End"}]},"mode":"hold"},{"binding":{"keys":[{"code":0,"label":"A"}]},"mode":"hold"},{"binding":{"keys":[{"code":105,"label":"F13"}]},"mode":"bogus"},
        {"binding":{"keys":[{"code":105,"label":"F13"}]},"mode":" Tap "},{"binding":{"modifiers":{},"key":{"code":115,"label":"Home"}},"mode":"double_tap"},
        {"binding":{"keys":[{"modifier":"option","side":"right"}]},"mode":"hold"},{"binding":{"keys":[{"code":107,"label":"F14"}]},"mode":"hold"}]})";
    Both b;
    b.put("settings.json", rows);
    const HexData d = b.read();
    CHECK(value(d, "hotkey") == "fn" && join(d.skipped, ";") == "extra_dictation_hotkeys[4];extra_dictation_hotkeys[5]" && d.summary() == "2 settings");
    CHECK(b.run().settings == 2 && b.value("extra_dictation_hotkeys") == "custom:auto:End custom:tap:F13 custom:2x:Home right-option");
    CHECK(b.run().settings == 1 && slugs(b.settings->extra_dictation_hotkeys) == "custom:auto:End custom:tap:F13 custom:2x:Home right-option");  // Nothing is new.
    b.put("settings.json", R"({"dictation_hotkey":{"keys":[{"modifier":"option"}]}})");  // This shortcut also has the right key.
    CHECK(b.run().settings == 2 && b.value("extra_dictation_hotkeys") == "custom:auto:End custom:tap:F13 custom:2x:Home");

    // The shortcuts of the user stay, and other shortcuts keep their keys.
    Both c;
    CHECK(c.settings.update([](Settings & s) { s.extra_dictation_hotkeys = { *Binding::parse("custom:F15") }, s.cancel_hotkey = *CancelKey::parse("custom:F13"), s.paste_last_hotkey = Binding::parse("custom:tap:Home"); }));
    c.put("settings.json", rows);
    CHECK(c.run().hotkey && c.value("extra_dictation_hotkeys") == "custom:F15 custom:auto:End right-option custom:F14");

    const auto f14 = [](std::string_view more) { return hex3(std::format(R"({{{}"extra_dictation_hotkeys":[{{"binding":{{"keys":[{{"code":107,"label":"F14"}}]}}}}]}})", more)); };
    CHECK(slugs(f14("").shortcuts) == "custom:auto:F14" && slugs(f14(R"("labs":{"more_dictation_shortcuts":true},)").shortcuts) == "custom:auto:F14" && f14(R"("labs":{"more_dictation_shortcuts":false},)").shortcuts.empty());
    const HexData chat = hex3(R"({"extra_dictation_hotkeys":[{"binding":{"keys":[{"code":107,"label":"F14"}]},"mode":"tap","dictation_mode":"Email"},{"binding":{"keys":[{"code":113,"label":"F15"}]},"mode":"hold","dictation_mode":"  "}]})");
    CHECK(slugs(chat.shortcuts) == "custom:tap:F14 custom:F15" && join(chat.skipped, ";") == "extra_dictation_hotkeys.dictation_mode");
    CHECK(hex3(R"({"extra_dictation_hotkeys":null})").skipped.empty() && join(hex3(R"({"extra_dictation_hotkeys":{}})").skipped, ";") == "extra_dictation_hotkeys");
    CHECK_EQ(join(hex3(R"({"extra_dictation_hotkeys":[7,{"mode":"bogus"},{"mode":3},{}]})").skipped, ";"), "extra_dictation_hotkeys[0];extra_dictation_hotkeys[1];extra_dictation_hotkeys[2]");
}
TEST("the history of Hex 3") {
    const HexData d = hex3("{}", R"({"version":1,"next_id":2,"note":"\"entries\":[fake]","entries":[
        {"id":1,"timestamp_ms":1700000000000,"cancelled":false,"raw_text":"hello","final_text":"Hello.","application":"com.example.App","processing":{"profile":"polished"},"audio_ms":1200,"inference_ms":83,"model":"parakeet"},
        {"timestamp_ms":9,"raw_text":"raw only","final_text":null,"application":null,"model":null,"cancelled":null},{"timestamp_ms":6,"raw_text":"  ","final_text":""},
        {"timestamp_ms":7,"cancelled":true,"raw_text":"bye","final_text":"Bye"},{"timestamp_ms":8,"raw_text":"caf\u00E9","final_text":"line1\nline2 \"q\""}]})");
    CHECK(d.history_error.empty() && d.history.size() == 3 && d.empty == 1 && d.cancelled == 1);
    const Entry & e = d.history.at(0);
    CHECK(e.created_ms == 1'700'000'000'000 && e.text == "Hello." && e.raw == "hello" && e.app == "com.example.App" && e.model == "parakeet" && e.audio_ms == 1200 && e.asr_ms == 83);
    CHECK(d.history[1].text == "raw only" && d.history[1].app.empty() && d.history[2].raw == "café" && d.history[2].text == "line1\nline2 \"q\"");
    CHECK_EQ(d.summary(), "3 transcripts");

    const std::pair<const char *, const char *> damaged[] = {
        { "not json", "incomplete or malformed JSON object" },
        { "[]", "incomplete or malformed JSON object" },
        { R"({"entries":[{"timestamp_ms":1,"raw_text":"x"}]} garbage)", "incomplete or malformed JSON object" },
        { R"({"entries":[{"timestamp_ms":1,"raw_text":"x"}])", "incomplete or malformed JSON object" },
        { R"({"entries":[{"timestamp_ms":1,"raw_text":"x","cancelled":truefoo}]})", "incomplete or malformed JSON object" },
        { R"({"entries":[{"timestamp_ms":1,"raw_text":"bad\q"}]})", "incomplete or malformed JSON object" },
        { R"({"version":1})", "missing entries array" },
        { R"({"entries":{}})", "missing entries array" },
        { R"({"entries":[{"timestamp_ms":1,"raw_text":"x"},7]})", "entries array contains a non-object element" },
        { R"({"entries":[{"timestamp_ms":99999999999999999999999,"raw_text":"x"}]})", "malformed history entry" },
        { R"({"entries":[{"raw_text":"x"}]})", "malformed history entry" },
        { R"({"entries":[{"timestamp_ms":0,"raw_text":"x"}]})", "malformed history entry" },
        { R"({"entries":[{"timestamp_ms":-5,"raw_text":"x"}]})", "malformed history entry" },
        { R"({"entries":[{"timestamp_ms":1,"audio_ms":-1,"raw_text":"x"}]})", "malformed history entry" },
        { R"({"entries":[{"timestamp_ms":1,"raw_text":7}]})", "malformed history entry" },
        { R"({"entries":[{"timestamp_ms":1,"raw_text":"x","cancelled":1}]})", "malformed history entry" },
    };
    for (const auto & [json, error] : damaged) {
        const HexData bad = hex3("{}", json);
        CHECK_EQ(bad.history_error, std::format("invalid Hex history.json: {}", error));
        CHECK(bad.history.empty());
    }
}
TEST("damaged files of Hex 3") {
    const auto settings_error = [](std::string_view text) { return hex3(text).settings_error; };
    const std::string json = "{\"typing_wpm\":72}", exact = json + std::string((1 << 20) - json.size(), ' ');
    CHECK(settings_error(exact).empty() && value(hex3(exact), "typing_wpm") == "72");
    CHECK_EQ(settings_error(exact + " "), "Hex settings.json exceeds 1 MiB limit");
    CHECK_EQ(settings_error("\xff\xfe"), "Hex settings.json is not valid UTF-8");
    for (const char * bad : { "", "   ", "[]", "{]", "{\"a\": [1}", "{\"a\":1,}", "{\"a\":1} trailing", "{\"a\": \"unterminated}", "{\"clean_up_what_i_say\":true, \"broken\": }", "[{\"clean_up_what_i_say\":true}]" }) {
        CHECK_EQ(settings_error(bad), "Hex settings.json is not a valid complete JSON object");
        CHECK(hex3(bad).values.empty());
    }
    Both b;
    CHECK_EQ(b.import(b.read()).error().message, "No Hex 3 settings.json or history.json found");
    CHECK(::mkdir((b.hex + "/history.json").c_str(), 0700) == 0);
    CHECK_EQ(b.import(b.read()).error().message, "could not read Hex history.json");
    b.put("settings.json", "{\"typing_wpm\":88}");
    CHECK_EQ(b.run().note(), "Imported 1 setting from Hex. History skipped: could not read Hex history.json.");
    b.put("settings.json", "{\"typing_wpm\":99");
    CHECK_EQ(b.import(b.read()).error().message, "Hex settings.json is not a valid complete JSON object");
    CHECK_EQ(b.value("typing_wpm"), "88");
    CHECK(remove_tree(b.hex + "/history.json").has_value() && ::symlink("/dev/zero", (b.hex + "/history.json").c_str()) == 0);
    CHECK_EQ(b.read().history_error, "could not read Hex history.json");
}
TEST("an import from Hex 3 adds what is new") {
    Both b;
    CHECK(b.history.add({ .created_ms = 1'700'000'009'000, .text = "Local newest" }) && b.history.add({ .created_ms = 1'700'000'500'000, .text = "Now" }));
    CHECK(b.settings.update([](Settings & s) {
        s.replacements    = { { "open code", "ExistingOC" } };
        s.dictation_modes = { s.dictation_modes[0], Mode{ .id = "user-1", .name = "existing", .apps = { "KeepMe" }, .style = Style::notes } };
    }));
    b.put("settings.json", R"({"clean_up_what_i_say":false,"history_retention":"week","replacements":[{"matched_phrase":"OPEN CODE","output":"OpenCode"},{"matched_phrase":"hex three","output":"Hex 3"}],
        "dictation_hotkey":{"keys":[{"modifier":"control","side":"left"}]},"double_tap_lock":false,"paste_last_hotkey":null,
        "dictation_processing":{"modes":[{"name":"Chat","applications":["Slack"],"transformations":["bad/script"]},{"name":"Existing","applications":["ShouldNotClobber"]}]},
        "capture":{"routing":{"autoSend":"confident","smartRouting":false,"jevApiKey":"sk-secret-do-not-copy","sites":{"https://www.Example.com/org/repo":"~/code/repo"},"apps":{"com.apple.Notes":"ses_notes"},
                              "terminals":{"~/code/repo":"ses_term","/":"ses_bad","~":"ses_home"}}}})");
    b.put("history.json", R"({"entries":[{"timestamp_ms":1700000001000,"raw_text":"one","final_text":"One.","audio_ms":500,"inference_ms":20},{"timestamp_ms":1700000001000,"raw_text":"one","final_text":"One."},
        {"timestamp_ms":1700000010000,"raw_text":"two","final_text":"Two."},{"timestamp_ms":5,"raw_text":"","final_text":""}]})");
    const std::string before = fingerprint(b.hex);
    int               signals = 0;
    const auto        seen    = b.history.changed.connect([&] { ++signals; });

    const Imported done = b.run();
    CHECK_EQ(done.note(), "Imported 2 transcripts, 1 replacement, 1 mode, 3 settings from Hex (2 skipped). Skipped unsupported: mode 'Chat': transformation 'bad/script'.");
    CHECK(done.duplicates == 1 && done.empty == 1 && done.hotkey && done.routes == 3u && signals == 1);
    CHECK_EQ(rules(b.settings->replacements), "open code=>ExistingOC;hex three=>Hex 3");
    CHECK(b.value("hotkey") == "custom:lctrl" && b.value("paste_last_hotkey") == "none" && b.value("cleanup_enabled") == "0" && b.settings->history_retention == Retention::forever);
    CHECK(b.settings->dictation_modes.size() == 3 && b.settings->dictation_modes[1].apps[0] == "KeepMe" && b.settings->dictation_modes[2].name == "Chat");
    std::string order;
    const auto  history = b.history.open();
    history->search({}, [&](const Entry & e) { return std::format_to(std::back_inserter(order), "{}:{} ", e.id, e.text), true; });
    CHECK_EQ(order, "2:Now 4:Two. 1:Local newest 3:One. ");  // The place comes from the time, and the ids are new.

    const auto routes = b.router.config();
    CHECK(routes.auto_send == router::AutoSend::confident && !routes.smart_routing && routes.sites.at(0).pattern == "example.com/org/repo" && routes.sites[0].session == home_path("code/repo"));
    CHECK(routes.apps.size() == 1 && routes.terminals.size() == 1 && routes.terminals[0].pattern == home_path("code/repo"));
    CHECK(!read_file(b.cex + "/annotation-router/config.json")->contains("secret"));

    const Imported again = b.run();
    CHECK_EQ(again.note(), "Imported 3 settings from Hex (4 skipped). Skipped unsupported: mode 'Chat': transformation 'bad/script'.");
    CHECK(b.history.open()->totals().entries == 4 && b.settings->dictation_modes.size() == 3 && signals == 1);
    CHECK_EQ(fingerprint(b.hex), before);
}
TEST("the vocabulary of Hex 3 becomes terms") {
    Both b;
    // An older version of Cex made these rules from the terms. The last two are different: one is from the user, and one also changes parts of words.
    CHECK(b.settings.update([](Settings & s) { s.replacements = parse_replacements("opencode=>OpenCode;open coat=>OpenCode;keep me=>KeepMe;~blood hacks=>BloodHex"); }));
    b.put("settings.json", R"({"typing_wpm":77,"replacements":[{"matched_phrase":"open kode","output":"Mine"}],
                               "vocabulary":[{"term":"OpenCode","sounds_like":["open coat","open kode"]},{"term":"BloodHex","sounds_like":["blood hacks"]}]})");
    CHECK_EQ(b.run().note(), "Imported 1 replacement, 2 vocabulary terms from Hex.");
    CHECK_EQ(rules(b.settings->replacements), "keep me=>KeepMe;~blood hacks=>BloodHex;open kode=>Mine");
    CHECK_EQ(terms(b.settings->vocabulary), "OpenCode [open coat, open kode]; BloodHex [blood hacks]");
    CHECK_EQ(plain_transcript("open coat and open kode", *b.settings), "OpenCode and Mine");  // The rule of the user goes first.
    CHECK_EQ(b.run().note(), "Imported 1 setting from Hex.");
    b.put("settings.json", R"({"vocabulary":[{"term":"opencode","sounds_like":["open code"]}]})");
    CHECK_EQ(b.run().note(), "Updated vocabulary from Hex.");
    CHECK_EQ(terms(b.settings->vocabulary), "OpenCode [open coat, open kode, open code]; BloodHex [blood hacks]");
    CHECK_EQ(b.run().note(), "No new replacements in Hex.");
    CHECK_EQ((Imported{ .duplicates = 2, .terms = 1, .settings = 3, .hotkey = true, .new_sounds = true }.note()), "Imported 1 vocabulary term, 3 settings from Hex (2 skipped).");
    CHECK_EQ((Imported{ .duplicates = 2, .new_sounds = true }.note()), "Updated vocabulary from Hex (2 skipped).");
}
TEST("the time limits only grow, and a mode gets a new transformation") {
    Both b;
    CHECK(b.settings.update([](Settings & s) { s.history_retention = Retention::week; }));
    b.put("settings.json", R"({"history_retention":"day","meetings":{"retention":"day"},"shortcut_mode":"toggle"})");
    CHECK(b.run().settings == 1 && b.value("history_retention") == "7d" && b.value("meetings_retention") == "7d" && b.value("hotkey") == "option-tap");
    b.put("settings.json", R"({"history_retention":"forever","meetings":{"retention":"month"},"dictation_processing":{"modes":[{"name":"Mail"}]}})");
    CHECK(b.run().settings == 2 && b.value("history_retention") == "forever" && b.value("meetings_retention") == "30d" && b.settings->dictation_modes.at(1).transform == "none");
    b.put("settings.json", R"({"dictation_processing":{"modes":[{"name":"MAIL","transformations":["custom"]}]}})");
    CHECK(b.run().modes == 0 && b.settings->dictation_modes.at(1).transform == "custom" && b.settings->dictation_modes.at(1).name == "Mail");
    CHECK_EQ(Imported{}.note(), "No new replacements in Hex.");
    CHECK_EQ((Imported{ .has_history = true }.note()), "No new items in Hex.");
    CHECK_EQ((Imported{ .duplicates = 2, .has_history = true }.note()), "No new items in Hex (2 transcripts skipped).");
    CHECK_EQ((Imported{ .replacements = 2, .settings = 1 }.note()), "Imported 2 replacements from Hex.");
}

// --- Hex 4 ---------------------------------------------------------------------------------------------------------------

TEST("an import from Hex 4") {
    Both b;
    CHECK(b.history.add({ .created_ms = 50, .text = "Mine" }).has_value() && make_folders(b.hex + "/recordings"));
    b.put("recordings/rec-2.wav", "two");
    b.put("recordings/rec-3.wav", "three");
    b.put("secret.wav", "secret");
    CHECK(::symlink((b.hex + "/secret.wav").c_str(), (b.hex + "/recordings/rec-9.wav").c_str()) == 0);
    sql(b.hex + "/history.sqlite", std::string(kTables) + R"sql(
        ALTER TABLE transcripts ADD COLUMN audio_path TEXT NOT NULL DEFAULT ''; ALTER TABLE transcripts ADD COLUMN audio_bytes INTEGER NOT NULL DEFAULT 0;
        ALTER TABLE transcripts ADD COLUMN prev_final_text TEXT NOT NULL DEFAULT ''; ALTER TABLE transcripts ADD COLUMN cleanup_ms INTEGER NOT NULL DEFAULT 0;
        ALTER TABLE transcripts ADD COLUMN prev_raw_text TEXT NOT NULL DEFAULT ''; ALTER TABLE transcripts ADD COLUMN prev_model_name TEXT NOT NULL DEFAULT '';
        ALTER TABLE transcripts ADD COLUMN prev_asr_ms INTEGER NOT NULL DEFAULT -1;
        INSERT INTO transcripts (created_ms, raw_text, final_text, app_bundle, model_name, duration_ms, asr_ms, word_count, audio_path, audio_bytes, prev_final_text, cleanup_ms, prev_raw_text, prev_model_name, prev_asr_ms) VALUES
            (10, 'um one', 'One.', 'com.a', 'p.gguf', 900, 40, 1, '', 0, 'Uno.', 7, 'uno', 'old.gguf', 33),
            (99, 'two', 'Two.', 'com.b', 'p.gguf', 800, 30, 1, '/elsewhere/recordings/rec-2.wav', 3, 'Zwei.', 0, '', '', -1),
            (98, 'x', 'Out.', '', '', -5, 99999999999, 1, '../secret.wav', 6, '', 0, '', '', -1), (97, 'x', 'Link.', '', '', 1, 1, 1, '/x/rec-9.wav', 6, '', 0, '', '', -1), (96, '', ' ', '', '', 1, 1, 0, '', 0, '', 0, '', '', -1);
        INSERT INTO settings VALUES ('scope','silk-braid'), ('haptics','0'), ('hotkey','fn-tap'), ('history_retention','24h'), ('first_launch_done','1'), ('onboarding_done','1'), ('extra_dictation_hotkeys','custom:auto:End bad fn custom:F13'), ('labs_hud_height','1'), ('labs_hud_bottom_gap','96'), ('updater_rollout_bucket','7'), ('model_path','/missing.gguf'), ('unknown','1'),
            ('sfx_volume','9'), ('meetings_providers','zoom.us|Zoom|always_record;bad;meet.google.com|Meet|never'), ('auto_submit_apps','com.a,com.b'), ('snippets','sig=>Best\nAlex'), ('stop_phrase_text','over and out'),
            ('replacements','OpenCode=>OpenCode;open code=>OpenCode;~colour=>color;um=>'), ('vocab_v2_hexwords','{"version":1,"terms":[{"term":"OpenCode","soundsLike":["open code"]}]}'),
            ('personal_commands','c1' || char(9) || 'my mail' || char(9) || 'a\tb\nc' || char(9) || '0' || char(10) || 'bad line'),
            ('dictation_modes','global' || char(9) || 'Global' || char(9) || '1' || char(9) || char(9) || char(9) || 'casual' || char(9) || '1' || char(9) || '0' || char(9) || '0' || char(9) || '\e' || char(9) || '\e' || char(9) || '\e' || char(10) ||
                'm1' || char(9) || 'Ch\tat' || char(9) || '0' || char(9) || 'Slack|a\|b' || char(9) || '.slack.com' || char(9) || 'notes' || char(9) || '0' || char(9) || '1' || char(9) || '1' || char(9) || 'm.gguf' || char(9) || 'de' || char(9) || 'a=>b\\;c' || char(9) || 'lowercase' ||
                char(10) || 'broken' || char(9) || 'row');
    )sql");
    const std::string before = fingerprint(b.hex);
    const HexData     data   = b.read();
    CHECK_EQ(data.summary(), "4 transcripts, 2 replacements, 1 vocabulary term, 1 snippet, 1 command, 2 modes, 10 settings");
    const Imported done = b.run();
    CHECK_EQ(done.note(), "Imported 4 transcripts, 2 replacements, 1 vocabulary term, 1 snippet, 1 command, 2 modes, 9 settings from Hex (1 skipped).");

    CHECK(b.value("labs_hud_height") == "1" && b.value("labs_hud_bottom_gap") == "96");
    CHECK(b.value("scope") == "silk-braid" && b.value("haptics") == "0" && b.value("hotkey") == "fn-tap" && b.value("history_retention") == "forever" && !b.settings->first_launch_done && b.settings->updater_rollout_bucket == -1);
    CHECK(b.value("model_path").empty() && b.settings->auto_submit_apps.size() == 2 && b.value("stop_phrase_text") == "over and out" && b.value("extra_dictation_hotkeys") == "custom:auto:End custom:F13");
    CHECK(b.settings->meetings_providers == std::vector<MeetingApp>{ { "zoom.us", "Zoom", MeetingPolicy::always_record }, { "meet.google.com", "Meet", MeetingPolicy::never_offer } });
    CHECK_EQ(rules(b.settings->replacements), "~colour=>color;um=>");
    CHECK(b.settings->vocabulary == std::vector<Term>{ { "OpenCode", { "open code" } } } && b.settings->snippets == std::vector<Snippet>{ { "sig", "Best\nAlex" } });
    CHECK(b.settings->personal_commands == std::vector<TextCommand>{ { "c1", "my mail", "a\tb\nc", false } });
    const auto & modes = b.settings->dictation_modes;
    CHECK(modes.size() == 2 && modes[0].global && modes[0].style == Style::casual && !modes[0].clean && modes[0].model.empty());
    CHECK(modes[1] == Mode{ .id = "m1", .name = "Ch\tat", .apps = { "Slack", "a|b" }, .hosts = { ".slack.com" }, .style = Style::notes, .cjk_spacing = false, .send = true, .model = "m.gguf", .language = "de",
                            .replacements = { { "a", "b;c" } }, .transform = "lowercase" });

    const auto h = b.history.open();
    std::string order;
    h->search({}, [&](const Entry & e) { return std::format_to(std::back_inserter(order), "{}:{}:{} ", e.id, e.text, e.audio), true; });
    CHECK_EQ(order, "5:Two.:rec-5.wav 4:Out.: 3:Link.: 1:Mine: 2:One.: ");
    const auto two = h->get(5), one = h->get(2), out = h->get(4);
    CHECK(two && read_file(b.history.recording(*two)) == "two" && two->audio_bytes == 3 && two->old_text == "Zwei." && two->old_raw == "two" && two->old_model == "p.gguf");
    CHECK(one && one->raw == "um one" && one->cleanup_ms == 7 && one->old_raw == "uno" && one->old_model == "old.gguf" && one->old_asr_ms == 33 && one->app == "com.a" && one->audio_ms == 900);
    CHECK(out && out->audio_ms == 0 && out->asr_ms == UINT32_MAX && out->audio_bytes == 0);
    CHECK_EQ(list_folder(b.history.recordings()).size(), 1u);
    CHECK_EQ(b.run().note(), "Imported 8 settings from Hex (5 skipped).");
    CHECK_EQ(fingerprint(b.hex), before);
}
TEST("the database of Hex 4 stays as it is while Hex runs") {
    Both              b;
    const std::string path = b.hex + "/history.sqlite";
    sqlite3 *         db   = nullptr;  // Hex holds the database open, and the last changes are only in the log.
    CHECK(::sqlite3_open(path.c_str(), &db) == SQLITE_OK && ::sqlite3_exec(db, "PRAGMA journal_mode=WAL; PRAGMA wal_autocheckpoint=0;", nullptr, nullptr, nullptr) == SQLITE_OK);
    CHECK(::sqlite3_exec(db, kTables, nullptr, nullptr, nullptr) == SQLITE_OK);
    CHECK(::sqlite3_exec(db, "INSERT INTO transcripts VALUES (1, 5, 'a', 'A', '', '', 1, 1, 1)", nullptr, nullptr, nullptr) == SQLITE_OK);
    const std::string before = fingerprint(b.hex);
    const HexData     data   = b.read();
    CHECK(data.history.size() == 1 && data.history_error.empty() && data.settings_error.empty());
    CHECK_EQ(fingerprint(b.hex), before);
    ::sqlite3_close(db);
}
TEST("a damaged database of Hex 4") {
    for (const std::string & bytes : { std::string("SQLite format 3\0garbage", 23), std::string(100'000, 'x'), std::string() }) {
        Both b;
        b.put("history.sqlite", bytes);
        const HexData d = b.read();
        CHECK(d.settings_error == "could not read Hex history.sqlite" && d.history.empty() && !b.import(d));
    }
    Both b;
    sql(b.hex + "/real.sqlite", kTables);
    CHECK(::symlink((b.hex + "/real.sqlite").c_str(), (b.hex + "/history.sqlite").c_str()) == 0);
    CHECK_EQ(b.read().settings_error, "could not read Hex history.sqlite");
    // A half of the pages is gone.
    Both c;
    sql(c.hex + "/history.sqlite", std::string(kTables) + "WITH RECURSIVE n(i) AS (SELECT 1 UNION ALL SELECT i + 1 FROM n WHERE i < 2000) INSERT INTO transcripts SELECT i, i, 'raw', 'text ' || i, '', '', 1, 1, 2 FROM n;");
    const auto whole = *read_file(c.hex + "/history.sqlite");
    CHECK_EQ(c.read().history.size(), 2000u);
    c.put("history.sqlite", std::string_view(whole).substr(0, whole.size() / 2));
    CHECK(c.read().history.empty() && !c.read().history_error.empty());
}
TEST("both versions of Hex at once") {
    Both b;
    const std::string old = b.dir / "old";
    CHECK(make_folders(old) && write_file(old + "/settings.json", R"({"typing_wpm":50,"clean_up_what_i_say":false,"shortcut_mode":"toggle"})") && write_file(old + "/history.json", R"({"entries":[{"timestamp_ms":5,"final_text":"A"},{"timestamp_ms":4,"final_text":"Old"}]})"));
    sql(b.hex + "/history.sqlite", std::string(kTables) + "INSERT INTO settings VALUES ('typing_wpm','70'), ('hotkey','fn'); INSERT INTO transcripts VALUES (1, 5, 'a', 'A', '', '', 1, 1, 1);");
    ::setenv("BLOOD_HEX_HOME", b.hex.c_str(), 1);
    ::setenv("HEX_APPLICATION_SUPPORT_DIR", old.c_str(), 1);
    const auto folders = hex_folders();
    CHECK(folders == std::vector<std::string>{ b.hex, old });
    const HexData d = read_hex(folders);
    CHECK(value(d, "typing_wpm") == "70" && value(d, "cleanup_enabled") == "0" && value(d, "hotkey") == "fn" && !d.press && d.history.size() == 3);
    CHECK_EQ(b.import(d)->note(), "Imported 2 transcripts, 3 settings from Hex (1 skipped).");

    // A folder that has only meetings counts too.
    const std::string empty = b.dir / "empty", meetings = b.dir / "meetings only";
    CHECK(make_folders(empty) && make_folders(meetings + "/meetings/m-1"));
    ::setenv("BLOOD_HEX_HOME", empty.c_str(), 1);
    CHECK(hex_folders() == std::vector<std::string>{ old });
    ::setenv("HEX_APPLICATION_SUPPORT_DIR", meetings.c_str(), 1);
    CHECK(hex_folders() == std::vector<std::string>{ meetings });
    ::setenv("HEX_APPLICATION_SUPPORT_DIR", empty.c_str(), 1);
    CHECK(hex_folders().empty());
    ::unsetenv("BLOOD_HEX_HOME");
    ::unsetenv("HEX_APPLICATION_SUPPORT_DIR");
}
TEST("the files of Hex 4") {
    Both       b;
    const auto file = [](const std::string & path, std::string_view text) { CHECK(make_folders(folder_of(path)) && write_file(path, text)); };
    const auto fill = [&](const std::string & captures) {
        for (const char * name : { "screenshots/Hex Screenshot 1.png", "screenshots/two.JPG", "screenshots/.DS_Store", "screenshots/notes.txt", "screen-recordings/a.mp4", "screen-recordings/a.mp4.part",
                                   "annotations/n1.hexannotation/annotation.json", "annotations/n1.hexannotation/frames/1.png", "annotations/old.scrawl/scrawl.json", "annotations/lost.hexannotation.zip" })
            file(std::format("{}/{}", captures, name), name);
        CHECK(::symlink("/etc/hosts", (captures + "/screenshots/link.png").c_str()) == 0);
        file(captures + "/annotation-router/config.json", R"({"auto_send":"never","last_session":"ses_9","aliases":[],"sites":[{"pattern":"a.com","session":"ses_1","title":"One","server":""},{"pattern":"b.com","session":"ses_2"}],
                                                              "apps":[{"pattern":"com.apple.Notes","session":"/work/notes"}]})");
        file(b.hex + "/transform-trust.json", R"({"approved":"abc"})");
        file(b.hex + "/meetings/m-1/manifest.json", R"({"schema_version":1,"id":"m-1","title":"Plan","status":"complete","created_at_ms":1781990000000})");
        file(b.hex + "/meetings/m-1/transcript.ndjson", "{\"source\":\"system\",\"start_ms\":0,\"end_ms\":1000,\"text\":\"hello\"}\n");
    };
    sql(b.hex + "/history.sqlite", kTables);
    fill(b.hex);
    const std::string before = fingerprint(b.hex);
    CHECK_EQ(b.read().summary(), "2 screenshots, 1 screen recording, 2 annotations, 1 meeting");
    const Imported done = b.run();
    CHECK_EQ(done.note(), "Imported 3 routing rules, 2 screenshots, 1 screen recording, 2 annotations, 1 meeting from Hex.");
    CHECK(done.approval && read_file(b.cex + "/transform-trust.json") == R"({"approved":"abc"})");
    CHECK(read_file(b.cex + "/screenshots/two.JPG") == "screenshots/two.JPG" && read_file(b.cex + "/annotations/n1.hexannotation/frames/1.png").has_value() && file_exists(b.cex + "/meetings/m-1/manifest.json"));
    CHECK(list_folder(b.cex + "/screenshots").size() == 2 && list_folder(b.cex + "/screen-recordings").size() == 1 && list_folder(b.cex + "/annotations").size() == 2);
    CHECK(b.router.config().auto_send == router::AutoSend::never && b.router.config().last_session == "ses_9" && b.router.config().sites.size() == 2);

    // The second import finds everything. The choices of the user in Cex stay, and only the rules for new places come in.
    CHECK_EQ(b.run().note(), "No new items in Hex.");
    CHECK(b.router.save({ .auto_send = router::AutoSend::confident, .sites = { { .pattern = "a.com", .session = "mine" } } }) && write_file(b.cex + "/transform-trust.json", "mine") && write_file(b.cex + "/screenshots/two.JPG", "mine"));
    const Imported again = b.run();
    CHECK(again.routes == 2u && !again.approval && again.files().empty() && read_file(b.cex + "/transform-trust.json") == "mine" && read_file(b.cex + "/screenshots/two.JPG") == "mine");
    CHECK(b.router.config().auto_send == router::AutoSend::confident && b.router.config().sites.at(0).session == "mine" && b.router.config().sites.at(1).session == "ses_2");
    CHECK_EQ(fingerprint(b.hex), before);
}
TEST("a folder for the captures that both apps use") {
    Both              b;
    const std::string own = b.dir / "my captures";
    CHECK(make_folders(own + "/screenshots") && make_folders(own + "/annotation-router") && write_file(own + "/screenshots/a.png", "a"));
    CHECK(write_file(own + "/annotation-router/config.json", R"({"sites":[{"pattern":"a.com","session":"ses_1"}],"a key of Hex":1})"));
    CHECK(make_folders(b.hex + "/screenshots") && write_file(b.hex + "/screenshots/before.png", "from the time before the setting"));
    sql(b.hex + "/history.sqlite", std::format("{} INSERT INTO settings VALUES ('capture_folder','{}');", kTables, own));
    const std::string before = fingerprint(own);
    const Imported    done   = b.run();
    CHECK(done.routes == 0u && done.files().empty() && b.value("capture_folder") == own && !file_exists(b.cex + "/screenshots") && !file_exists(b.cex + "/annotation-router"));
    CHECK_EQ(fingerprint(own), before);
}
TEST("a mode of Hex 3 with the name Global") {
    Both b;
    b.put("settings.json", R"({"dictation_processing":{"modes":[{"name":"global","applications":["Notes"]},{"name":"Mail","applications":["Mail"]}]}})");
    CHECK(b.run().modes == 1 && b.settings->dictation_modes.size() == 2 && b.settings->dictation_modes[0].global && b.settings->dictation_modes[0].apps.empty());
}

}  // namespace cex
