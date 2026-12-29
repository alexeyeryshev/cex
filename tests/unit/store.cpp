#include "base/json.hpp"
#include "base/paths.hpp"
#include "check.hpp"
#include "store/history.hpp"
#include "store/shortcuts.hpp"
#include "store/times.hpp"

#include <algorithm>
#include <set>
#include <sys/stat.h>
#include <sys/wait.h>

namespace cex {
using V = std::vector<std::string>;

TEST("text rules") {
    const auto rules = parse_replacements("foo=>bar; ~x=>y\\;z\nline=>a\\nb;=>no;shrug=>¯\\_(ツ)_/¯");
    CHECK(rules.size() == 4 && rules[1].find == "x" && !rules[1].whole_word && rules[1].with == "y;z" && rules[2].with == "a\nb" && rules[3].with == "¯\\_(ツ)_/¯");
    CHECK(parse_replacements(print_rules(rules)) == rules);
}
TEST("settings") {
    const TempFolder  dir;
    const std::string path = dir / "new/settings.json";
    SettingsStore     a(path), b(path);
    int               calls = 0;
    const auto        sub   = b.changed.connect([&](const Settings & before) {
        if (++calls == 1) CHECK(before.haptics && !b->haptics);
    });
    CHECK(a.update([](Settings & s) {
        s.haptics      = false;
        s.replacements = { { "a", "b" } };
        s.dictation_modes.push_back({ .id = "x", .name = "Mail", .apps = { "com.apple.mail" }, .style = Style::casual });
    }));
    b.reload();
    CHECK(calls == 1 && b->dictation_modes == a->dictation_modes && b->replacements.size() == 1);
    b.reload();
    CHECK_EQ(calls, 1);
    CHECK(b.update([](Settings & s) {
        CHECK(set_setting(s, "scope", "silk") && set_setting(s, "live_preview", "off") && set_setting(s, "capture_area_hotkey", "custom:tap:cmd+shift+4"));
        CHECK(!set_setting(s, "hud_height", "29") && !set_setting(s, "no", "1"));
        for (const auto good : { "", "none", "lowercase", " my-script , a.b_2 " }) CHECK(set_setting(s, "dictation_transform", good));
        for (const auto bad : { ",", "a,,b", "a b", "../a", "é" }) CHECK(!set_setting(s, "dictation_transform", bad));
        CHECK(!set_setting(s, "dictation_transform", std::string(65, 'a')) && !set_setting(s, "dictation_transform", replace_all(std::string(33, 'a'), "a", "a,") + "a"));
    }));
    CHECK(!a->live_preview);
    a.reload();
    CHECK(a->live_preview == false && a->scope == Scope::silk_braid && !a->haptics);
    for (const auto & key : setting_keys()) {
        Settings   s = *a, t;
        const auto text = setting_text(s, key);
        CHECK(text && set_setting(t, key, *text) && setting_text(t, key) == text);
    }
    // A damaged value keeps its default, and a value of a newer version stays in the file.
    CHECK(write_file(path, R"({"future":{"a":[1,true,null]},"haptics":"bad","typing_wpm":60})"));
    a.reload();
    CHECK(a->typing_wpm == 60 && a->haptics);
    CHECK(a.update([](Settings & s) { s.typing_wpm = 45; }));
    CHECK(read_file(path)->contains("future"));
    CHECK(write_file(path, "broken"));
    a.reload();
    Settings careful;
    careful.meetings_retention = Retention::forever;
    CHECK(*a == careful && file_exists(path + ".damaged"));
    CHECK(a.update([](Settings & s) { s.typing_wpm = 45; }) && SettingsStore(path)->meetings_retention == Retention::forever);
}
TEST("strict values from the command line") {
    Settings   s;
    const auto set   = [&](std::string_view key, std::string_view text) { const auto ok = set_setting(s, key, text); return ok ? *setting_text(s, key) : ok.error().message; };
    for (const auto & [text, stored] : { std::pair("AUTO", "auto"), std::pair("en", "en"), std::pair(" DE ", "de"), std::pair("yue", "yue"), std::pair("zh-Hans", "zh-hans"), std::pair("pt-BR", "pt-br"),
                                         std::pair("es-419", "es-419"), std::pair("zh-Hans-CN", "zh-hans-cn") })
        CHECK_EQ(set("model_lang", text), stored);
    for (const char * bad : { "", "   ", "../..", "en/us", "en\\us", "en us", "en_US", "123", "a", "abcd", "en-", "-en", "en--us", "en-x", "en-123456789", "en-hans-cn-extra", "en.us", "é" })
        CHECK_EQ(set("model_lang", bad), std::format("model_lang does not accept the value \"{}\" (expected auto or ISO language code)", bad));
    CHECK_EQ(s.model_lang, "zh-hans-cn");
    // The error tells what is right. A setting of Hex 4 with another name is the same setting.
    CHECK_EQ(set("hud_height", "99"), "hud_height does not accept the value \"99\" (expected 26|28|30)");
    CHECK(set("labs_hud_height", "true") == "1" && set("labs_hud_bottom_gap", " 0 ") == "0" && set("labs_hud_bottom_gap", "400") == "400" && s.hud_height == Settings().hud_height);
    for (const char * bad : { "401", "-1", "abc", "" }) CHECK_EQ(set("labs_hud_bottom_gap", bad), std::format("labs_hud_bottom_gap does not accept the value \"{}\" (expected 0..400)", bad));
    CHECK_EQ(set("meetings_retention", "off"), "meetings_retention does not accept the value \"off\" (expected 24h|7d|30d|forever)");
    CHECK_EQ(set("compute_device", "tpu"), "compute_device does not accept the value \"tpu\" (expected auto|metal|cpu)");
    CHECK_EQ(set("haptics", "maybe"), "haptics does not accept the value \"maybe\" (expected true|false)");
    CHECK_EQ(set("live_preview", "maybe"), "live_preview does not accept the value \"maybe\" (expected auto|true|false)");
    CHECK_EQ(set("cancel_hotkey", "x"), "cancel_hotkey does not accept the value \"x\" (expected esc, none, or a shortcut such as custom:tap:F13)");
    CHECK_EQ(set("vocabulary", "x"), "vocabulary does not accept the value \"x\" (expected a JSON list)");
    for (const auto bad : { "stop", "a b", "ab cd", "123 456 789" })  // The dictation would not use such a phrase.
        CHECK_EQ(set("stop_phrase_text", bad), std::format("stop_phrase_text does not accept the value \"{}\" (expected at least two words and six letters)", bad));
    CHECK_EQ(set("stop_phrase_text", "всё готово"), "всё готово");
    CHECK(set(" scope_style ", "silk") == "silk-braid" && s.scope == Scope::silk_braid && set("onboarding_done", "yes") == "1" && s.first_launch_done);
}
TEST("other forms of a value") {
    const Settings defaults;
    Settings       s;
    const auto set = [&](std::string_view key, std::string_view text) { const auto ok = set_setting(s, key, text); return ok ? *setting_text(s, key) : ok.error().message; };
    struct Case {
        std::string_view key, text, stored;
    };
    const std::string long_text(300, 'x'), phrase = "stop now " + long_text, paste_last = Binding::paste_last().text();
    const Case        cases[] = {
        // An empty text brings back the shortcut of the first start, and "none" removes it.
        { "paste_last_hotkey", "OFF", "none" }, { "paste_last_hotkey", "  ", paste_last }, { "capture_area_hotkey", "custom:F13", "custom:F13" }, { "capture_area_hotkey", "", "none" },
        { "compute_device", "cpu", "cpu" }, { "compute_device", "", "auto" },
        { "unload_idle_minutes", "15m", "15" }, { "unload_idle_minutes", "1h", "60" },
        { "capture_timer_seconds", "+3", "3" }, { "hud_motion", "7", "sonar" }, { "hud_motion", "gmelt", "glass-melt" },
        { "signature_text", " Ann \n Paris ", "Ann \n Paris" }, { "signature_text", long_text, std::string_view(long_text).substr(0, 200) },
        { "stop_phrase_text", phrase, std::string_view(phrase).substr(0, 120) }, { "clipboard_phrase_text", "Paste\tTHE Clipboard", "paste the clipboard" }, { "clipboard_phrase_text", "", defaults.clipboard_phrase_text },
        { "meetings_providers", "us.zoom.xos | Zoom | ask_each_time; teams||never;bad;x|y|sometimes;teams|Again|always", "us.zoom.xos|Zoom|ask;teams|teams|never_offer" },
        { "replacements", "a=>b;=>c", "a=>b" }, { "snippets", "sig=>Ann;", "sig=>Ann" },
    };
    for (const auto & [key, text, stored] : cases) CHECK_EQ(set(key, text), stored);
}
TEST("a text without a rule does not delete the rules") {
    struct Case {
        std::string_view              key, good;
        std::vector<std::string_view> bad;
    };
    const Case cases[] = {
        { "snippets", "sig=>Ann", { "sig", "=>Ann", "a;b", "none", ";" } },
        { "replacements", "foo=>bar", { "foo", "=>bar", "~", "off", "[]" } },
        { "meetings_providers", "zoom|Zoom|ask", { "zoom", "zoom|Zoom", "zoom|Zoom|maybe", "|Zoom|ask", "[{}]", "[1]", R"([{"key":"a","label":"A","policy":"ask"},7])" } },
        { "vocabulary", R"([{"term":"Ghostty"}])", { "Ghostty", "{}", "null", "[1]", "[{}]", R"([{"term":"Zig"},{}])", R"([{"term":"Zig"}] x)" } },
        { "personal_commands", R"([{"trigger":"new para","text":"\n\n"}])", { "x", "[{}]", "[null]", "{}" } },
        { "dictation_modes", R"([{"id":"x","name":"Mail"}])", { "Mail", "[[]]", "{}", "[{}]" } },
    };
    for (const auto & [key, good, bad] : cases) {
        Settings s;
        const bool ok = set_setting(s, key, good).has_value();
        CHECK(ok);
        const std::string kept = *setting_text(s, key);
        CHECK(kept != *setting_text(Settings{}, key));
        for (const auto text : bad) {
            const auto set = set_setting(s, key, text);
            CHECK_EQ(set ? "accepted" : set.error().message, std::format("{} does not accept the value \"{}\" (expected {})", key, text, setting_values(key)));
            CHECK_EQ(*setting_text(s, key), kept);
        }
        CHECK(set_setting(s, key, "") || set_setting(s, key, "[]"));
        CHECK_EQ(*setting_text(s, key), *setting_text(Settings{ .dictation_modes = {} }, key));
    }
}
TEST("the values of each setting") {
    const std::pair<std::string_view, std::string_view> cases[] = {
        { "hud_height", "26|28|30" },     { "haptics", "true|false" },       { "live_preview", "auto|true|false" },   { "compute_device", "auto|metal|cpu" },
        { "snippets", "trigger=>text;trigger=>text" }, { "replacements", "from=>to;from=>to" }, { "meetings_providers", "app|name|policy;app|name|policy" }, { "signature_text", "at most 200 bytes" }, { "personal_commands", "a JSON list" }, { "no such key", "" },
    };
    for (const auto & [key, values] : cases) CHECK_EQ(setting_values(key), values);
    CHECK(setting_values("scope").contains("silk-braid|") && setting_values("scope_style") == setting_values("scope"));
    // Each of the printed names works.
    for (const auto & key : setting_keys()) {
        const std::string values = setting_values(key);
        if (!values.contains('|') || values.contains(';') || values.contains(' ')) continue;
        for (const auto value : split(values, '|')) {
            Settings s;
            CHECK(set_setting(s, key, value));
        }
    }
}
TEST("more than one shortcut for the dictation") {
    const TempFolder  dir;
    const std::string path = dir / "settings.json";
    SettingsStore     store(path);
    Settings          s;
    const auto        set = [&](std::string_view text) { const auto ok = set_setting(s, "extra_dictation_hotkeys", text); return ok ? *setting_text(s, "extra_dictation_hotkeys") : ok.error().message; };
    // The comma and the semicolon are keys too.
    CHECK_EQ(set("custom:auto:Key119\ncustom:tap:F13  custom:ctrl+, custom:2x:ctrl+;"), "custom:auto:End custom:tap:F13 custom:ctrl+, custom:2x:ctrl+;");
    for (const char * none : { "", "  ", "none", "OFF", "disabled" }) CHECK(set(none).empty() && s.extra_dictation_hotkeys.empty());
    // The way to press the keys does not make them different.
    CHECK_EQ(set("custom:auto:End custom:tap:End"), "custom:auto:End conflicts with Extra shortcut 2");
    CHECK_EQ(set("custom:F13 option-tap"), "option-tap conflicts with Primary shortcut");
    CHECK_EQ(set("custom:F13 custom:opt+shift+V"), "custom:opt+shift+V conflicts with Paste last");
    CHECK_EQ(set("custom:F13 custom:F14 custom:F15 custom:Home custom:End"), "at most 4 extra dictation shortcuts");
    CHECK(set("custom:auto:End bogus").contains("(expected at most 4 shortcuts") && s.extra_dictation_hotkeys.empty());

    // Each slot of the pages. `taken_by` ignores its own slot.
    set_keys(s, extra_slot(0), Binding::parse("custom:End"));
    set_keys(s, extra_slot(1), Binding::parse("fn"));
    set_keys(s, extra_slot(0), Binding::parse("custom:tap:End"));
    CHECK(keys_of(s, extra_slot(0))->text() == "custom:tap:End" && keys_of(s, extra_slot(1))->text() == "fn" && !keys_of(s, extra_slot(2)));
    CHECK(taken_by(s, *Binding::parse("custom:End"), extra_slot(0)).empty() && taken_by(s, *Binding::parse("custom:End"), extra_slot(1)) == "Extra shortcut 1");
    CHECK(taken_by(s, *Binding::parse("right-option"), extra_slot(2)) == "Primary shortcut" && name_of(Slot::text) == "Capture OCR");
    set_keys(s, extra_slot(0), {}), set_keys(s, extra_slot(3), {});
    CHECK_EQ(*setting_text(s, "extra_dictation_hotkeys"), "fn");
    set_keys(s, Slot::cancel, Binding{ .key = key::escape, .press = Press::tap });
    CHECK(s.cancel_hotkey == CancelKey{});

    // A new main shortcut removes the extra one with the same keys. A file that somebody changed cannot have more than four.
    CHECK(store.update([](Settings & n) { n.extra_dictation_hotkeys = { *Binding::parse("custom:End"), *Binding::parse("fn") }; }));
    CHECK(store.update([](Settings & n) { n.hotkey = *Binding::parse("fn-tap"); }) && setting_text(*store, "extra_dictation_hotkeys") == "custom:End");
    CHECK(write_file(path, R"({"extra_dictation_hotkeys":["bogus","custom:End","custom:tap:End","option","custom:F13","custom:F14","custom:F15","custom:Home"]})"));
    store.reload();
    CHECK_EQ(*setting_text(*store, "extra_dictation_hotkeys"), "custom:End custom:F13 custom:F14 custom:F15");
}
TEST("settings that Cex cannot read or does not know") {
    const TempFolder  dir;
    const std::string path = dir / "settings.json", text = R"({"meetings_retention":"30d","typing_wpm":60})";
    CHECK(write_file(path, text));
    SettingsStore a(path);
    CHECK_EQ(chmod(path.c_str(), 0), 0);
    a.reload();
    CHECK(a->typing_wpm == 60);
    SettingsStore b(path);
    CHECK(b->meetings_retention == Retention::forever && b->typing_wpm == Settings{}.typing_wpm);
    CHECK(!b.update([](Settings & now) { now.haptics = false; }) && b->haptics);
    CHECK_EQ(chmod(path.c_str(), 0600), 0);
    CHECK_EQ(*read_file(path), text);
    CHECK(b.update([](Settings & now) { now.haptics = false; }));
    CHECK(b->typing_wpm == 60 && b->meetings_retention == Retention::month);
    a.reload();
    CHECK(!a->haptics);
    for (const auto & [value, keep] : { std::pair(R"("1y")", Retention::forever), std::pair("7", Retention::forever), std::pair(R"("24h")", Retention::day) }) {
        CHECK(write_file(path, std::format(R"({{"meetings_retention":{0},"history_retention":{0}}})", value)));
        a.reload();
        CHECK(a->meetings_retention == keep && a->history_retention == keep);
    }
}

static V find(const std::string & path, std::string_view q, size_t limit = 25) {
    V          out;
    const auto h = History::open(path);
    CHECK(h);
    if (h)
        for (const Entry & e : h->find(q, limit)) out.emplace_back(e.text);
    return out;
}
static bool add(const std::string & path, std::initializer_list<Entry> entries) { return History::append(path, std::span(entries.begin(), entries.size())).has_value(); }

TEST("times for a search") {
    constexpr int64_t kNow = 1'798'554'600'000, kMinute = 60'000, kHour = 60 * kMinute, kDay = 24 * kHour;  // 29 December 2026, 14:30 UTC.
    const auto        zone = environment("TZ");
    ::setenv("TZ", "Europe/Amsterdam", 1);
    ::tzset();
    struct Case {
        std::string_view text;
        int64_t          utc, utc_end, local, local_end;
    };
    const Case cases[] = {
        { "now", kNow, kNow, kNow, kNow },
        { "90m", kNow - 90 * kMinute, kNow - 90 * kMinute, kNow - 90 * kMinute, kNow - 90 * kMinute },
        { " 36 H ", kNow - 36 * kHour, kNow - 36 * kHour, kNow - 36 * kHour, kNow - 36 * kHour },
        { "3d", kNow - 3 * kDay, kNow - 3 * kDay, kNow - 3 * kDay, kNow - 3 * kDay },
        { "2w", kNow - 14 * kDay, kNow - 14 * kDay, kNow - 14 * kDay, kNow - 14 * kDay },
        { "today", 1'798'502'400'000, 1'798'588'800'000, 1'798'498'800'000, 1'798'585'200'000 },
        { "Yesterday", 1'798'416'000'000, 1'798'502'400'000, 1'798'412'400'000, 1'798'498'800'000 },
        { "2026-07-01", 1'782'864'000'000, 1'782'950'400'000, 1'782'856'800'000, 1'782'943'200'000 },  // Summer time.
        { "2026-03-29", 1'774'742'400'000, 1'774'828'800'000, 1'774'738'800'000, 1'774'821'600'000 },  // A day with 23 hours.
        { "2026-03-29 15:04", 1'774'796'640'000, 1'774'796'640'000, 1'774'789'440'000, 1'774'789'440'000 },
        { "2026-12-28 15:04", 1'798'470'240'000, 1'798'470'240'000, 1'798'466'640'000, 1'798'466'640'000 },
        { "2026-12-28T15:04:05.999+01:00", 1'798'466'645'000, 1'798'466'645'000, 1'798'466'645'000, 1'798'466'645'000 },
        { "2026-12-28t15:04:05-0130", 1'798'475'645'000, 1'798'475'645'000, 1'798'475'645'000, 1'798'475'645'000 },
        { "2026-12-28T15:04Z", 1'798'470'240'000, 1'798'470'240'000, 1'798'470'240'000, 1'798'470'240'000 },
        { "1798470240", 1'798'470'240'000, 1'798'470'240'000, 1'798'470'240'000, 1'798'470'240'000 },  // Seconds, then milliseconds.
        { "1798470240000", 1'798'470'240'000, 1'798'470'240'000, 1'798'470'240'000, 1'798'470'240'000 },
    };
    for (const auto & c : cases) {
        CHECK_EQ(parse_time(c.text, kNow, {}).value_or(-1), c.utc);
        CHECK_EQ(parse_time(c.text, kNow, { .end = true }).value_or(-1), c.utc_end);
        CHECK_EQ(parse_time(c.text, kNow, { .local = true }).value_or(-1), c.local);
        CHECK_EQ(parse_time(c.text, kNow, { .local = true, .end = true }).value_or(-1), c.local_end);
    }
    for (const std::string_view bad : { "", "soon", "d", "-3d", "3 days", "3y", "12", "2026", "2026-13-01", "2026-02-30", "2026-12-28T", "2026-12-28T25:00", "2026-12-28 15", "2026-12-28T15:04:05x", "1969-12-31", "99999999d" })
        for (const bool local : { false, true }) CHECK(!parse_time(bad, kNow, { .local = local }));
    CHECK_EQ(parse_time("999999d", kNow, {}).value_or(-1), 0);
    zone.empty() ? ::unsetenv("TZ") : ::setenv("TZ", zone.c_str(), 1);
    ::tzset();
}
TEST("which entries go away") {
    constexpr int64_t kDay = 86'400'000, kNow = 1'798'000'000'000;
    CHECK(cutoff(Retention::day, kNow) == kNow - kDay && cutoff(Retention::week, kNow) == kNow - 7 * kDay && cutoff(Retention::month, kNow) == kNow - 30 * kDay);
    CHECK(!cutoff(Retention::off, kNow) && !cutoff(Retention::forever, kNow));  // "Off" stops only new entries.
}

TEST("history search") {
    const TempFolder  dir;
    const std::string p = dir / "h.cexlog";
    CHECK(find(p, "x").empty());  // No file yet.
    CHECK(add(p, { { .text = "Fix the cache key", .app = "Zed" }, { .text = "Keyboard cached été", .app = "Mail" } }));
    CHECK(add(p, { { .text = "Ship it", .app = "Cache App" } }));
    CHECK((find(p, "") == V{ "Ship it", "Keyboard cached été", "Fix the cache key" }));       // Newest first.
    CHECK((find(p, "cache key") == V{ "Keyboard cached été", "Fix the cache key" }));         // Prefixes, any order.
    CHECK((find(p, "CACHE") == V{ "Ship it", "Keyboard cached été", "Fix the cache key" }));  // Also the app name.
    CHECK((find(p, "cache", 1) == V{ "Ship it" }));
    CHECK((find(p, "ete") == V{ "Keyboard cached été" }) && (find(p, "ÉTÉ") == V{ "Keyboard cached été" }));
    CHECK((find(p, "it ca") == V{ "Ship it" }));
    CHECK(find(p, "ey").empty() && find(p, "zzyzx").empty() && find(p, "keys").empty() && find(p, "x", 0).empty());
    CHECK(find(p, "cache-key") == find(p, "cache key"));
    const auto h = History::open(p);
    CHECK(h && h->totals().entries == 3 && h->totals().words == 9 && h->places("cache").size() == 3 && h->places("").size() == 3);
    CHECK(h->get(2)->text == "Keyboard cached été" && !h->get(9));

    const std::string emoji = dir / "emoji.cexlog";
    CHECK(add(emoji, { { .text = "party tonight" }, { .text = "hello 🥹 world" }, { .text = "party 🎉 now" } }));
    // 🥹 is newer than Unicode 6.1, so it is a word. 🎉 is a symbol: it does not count next to a word, and it finds nothing alone.
    const std::pair<std::string_view, V> cases[] = {
        { "party 🎉", { "party 🎉 now", "party tonight" } }, { "🎉-party", { "party 🎉 now", "party tonight" } }, { "🎉 ♥ tonight ♥", { "party tonight" } }, { "🎉", {} }, { "🎉 ♥", {} },
        { "nothing 🎉", {} }, { "🥹", { "hello 🥹 world" } }, { "hello 🎉 🥹", { "hello 🥹 world" } }, { "party 🥹", {} }, { "?!", { "party 🎉 now", "hello 🥹 world", "party tonight" } },
    };
    for (const auto & [query, want] : cases) CHECK(find(emoji, query) == want);
}
TEST("history search against a direct implementation") {
    const TempFolder  dir;
    const std::string r = dir / "r.cexlog";
    const V           words{ "a", "ab", "abc", "abcdefghijklmnopqrstuv", "b", "ba", "key", "keyboard", "keys", "cache", "cached", "7", "77" };
    const auto        pick = [&] { return words[rng()() % words.size()]; };
    struct Row {
        std::string text, app;
    };
    std::vector<Row> rows;
    for (int i = 0; i < 3000; ++i) {
        Row row{ .text = {}, .app = pick() };
        for (unsigned n = rng()() % 12; n-- > 0;) row.text += pick() + (rng()() % 3 ? " " : ", ");
        rows.push_back(row);
    }
    std::vector<Entry> all;
    for (const Row & row : rows) all.push_back({ .text = row.text, .app = row.app });
    CHECK(History::append(r, all));
    for (int i = 0; i < 400; ++i) {
        V q;
        for (unsigned n = 1 + rng()() % 3; n-- > 0;) {
            q.push_back(pick());
            q.back().resize(1 + rng()() % q.back().size());
        }
        V want;
        for (size_t k = rows.size(); k-- > 0 && want.size() < 25;) {
            const auto starts = [&](const std::string & w) { return (" " + rows[k].text + " " + rows[k].app).contains(" " + w); };
            if (std::ranges::all_of(q, starts)) want.push_back(rows[k].text);
        }
        CHECK(find(r, join(q, " ")) == want);
    }
}
TEST("history changes") {
    const TempFolder dir;
    HistoryStore     store(dir / "h.cexlog", dir / "recordings");
    CHECK(make_folders(store.recordings()) && write_file(store.recordings() + "/rec-1.wav", "x") && write_file(dir / "rec-2.wav", "x"));
    int        calls = 0;
    const auto sub   = store.changed.connect([&] { ++calls; });
    const auto first = store.add({ .created_ms = 1000, .audio_bytes = 1, .audio_ms = 500, .text = "one two", .app = "A", .audio = "rec-1.wav" });
    CHECK(first && *first == 1 && store.add({ .created_ms = 2000, .text = "three", .audio = "../rec-2.wav" }) == 2);
    const auto h = store.open();
    CHECK(h && store.recording(*h->get(1)) == store.recordings() + "/rec-1.wav" && store.recording(*h->get(2)).empty());
    CHECK(store.retranscribed(1, { .text = "one two four", .raw = "raw", .model = "m", .asr_ms = 9 }));
    CHECK(store.open()->get(1)->text == "one two four" && store.open()->get(1)->can_undo() && store.open()->totals().words == 4);
    CHECK(h->get(1)->text == "one two");  // The old snapshot stays valid.
    CHECK(store.undo(1) && store.open()->get(1)->text == "one two" && !store.open()->get(1)->can_undo());
    CHECK(store.remove(1) && !store.open()->get(1) && !file_exists(store.recordings() + "/rec-1.wav"));
    CHECK(store.add({ .created_ms = 3000, .text = "next" }) == 3);  // An id does not come back.
    std::string name;  // Stays until the end of `add`.
    CHECK(store.add({ .created_ms = 4000, .text = "with sound" }, [&](Entry & e) { e.audio = name = std::format("rec-{}.wav", e.id), e.audio_bytes = 44; }) == 4);
    CHECK(store.open()->get(4)->audio == "rec-4.wav" && store.open()->totals().audio_bytes == 44);
    CHECK(store.remove(4));
    CHECK(store.remove_before(2500) && store.open()->totals().entries == 1 && store.clear() && store.open()->totals().entries == 0);
    CHECK_EQ(calls, 10);
    const auto t = History::Totals{ .entries = 1, .words = 900, .audio_ms = 360'000 };
    CHECK(t.words_per_minute() == 150 && t.seconds_saved(45) == 840);
}
TEST("damaged history files") {
    const TempFolder  dir;
    const std::string p = dir / "h.cexlog", d = dir / "d.cexlog";
    CHECK(add(p, { { .text = "Fix the cache key", .app = "Zed" }, { .text = "Keyboard cached", .app = "Mail" }, { .text = "Ship it", .app = "Cache App" } }));
    const std::string good = *read_file(p);
    for (size_t n = 0; n <= good.size(); ++n) {  // Every truncation.
        CHECK(write_file(d, std::string_view(good).substr(0, n)));
        if (const auto h = History::open(d)) (void) h->find("cache", 25);
        else CHECK(n < good.size() && !h.error().message.empty());
    }
    for (int i = 0; i < 4000; ++i) {
        std::string bad = good;
        for (unsigned k = 1 + rng()() % 3; k-- > 0;) bad[rng()() % bad.size()] = static_cast<char>(rng()());
        CHECK(write_file(d, bad));
        size_t n = 0;
        if (const auto h = History::open(d))
            for (const Entry & e : h->find("", 1000)) n += e.text.size() + e.raw.size() + e.app.size();
        CHECK(n <= bad.size() * 4);
        (void) History::rewrite(d, [](Entry & e) { return e.id != 2; });
    }
    CHECK(write_file(d, ""));  // A crash directly after the file was made.
    CHECK(find(d, "x").empty() && add(d, { { .text = "after a crash" } }) && find(d, "crash").size() == 1);
    CHECK(write_file(d, good + "partial record from a crash"));  // The header does not include the tail, so the next append replaces it.
    CHECK(find(d, "").size() == 3 && add(d, { { .text = "next" } }) && find(d, "").size() == 4);
    CHECK(!History::open(dir.path) && !add(dir / "none/h", { {} }));
}
TEST("a history file that Cex does not know") {
    const TempFolder  dir, recordings;
    const std::string d = dir / "h.cexlog", before = "this is some other file, and it is longer than the header of 64 bytes ......";
    HistoryStore      store(d, recordings.path);
    const auto        other = [&] { return store.unreadable().size() == 1 ? *read_file(dir / store.unreadable()[0].name) : std::string(); };
    CHECK(write_file(d, before));
    CHECK(!store.open());
    // The next dictation does not overwrite it. "Clear" and the time limit delete it.
    CHECK(store.add({ .text = "x" }) && find(d, "") == V{ "x" });
    CHECK_EQ(other(), before);
    CHECK(store.remove_before(now_ms() - 60'000) && other() == before);
    CHECK(store.remove_before(now_ms() + 60'000) && store.unreadable().empty() && find(d, "") == V{ "x" });
    CHECK(write_file(d, before) && write_file(recordings / "rec-7.wav", "sound") && write_file(recordings / "note.txt", "text"));
    CHECK(store.clear() && store.unreadable().empty() && find(d, "").empty());
    CHECK(!file_exists(recordings / "rec-7.wav") && file_exists(recordings / "note.txt"));
}
TEST("an error of the history waits until somebody takes it") {
    const TempFolder dir;
    HistoryStore     store(dir / "later/h.cexlog", dir / "recordings");
    int              calls = 0;
    const auto       sub   = store.changed.connect([&] { ++calls; });
    CHECK(make_folders(store.recordings()) && write_file(store.recordings() + "/rec-1.wav", "sound"));
    CHECK(!store.add({ .text = "lost" }) && calls == 1);
    CHECK_EQ(store.take_problem(), "Could not save transcript to history: cannot open h.cexlog: No such file or directory");
    CHECK(store.take_problem().empty());
    CHECK(!store.clear() && file_exists(store.recordings() + "/rec-1.wav"));  // Without a new file, everything stays.

    // The same work succeeds later, so the error is old. Other work does not hide it.
    CHECK(!store.add({ .text = "lost" }) && store.remove_before(1000) && !store.take_problem().empty());
    CHECK(!store.add({ .text = "lost" }) && make_folders(dir / "later") && store.add({ .created_ms = 1, .text = "saved" }) && store.take_problem().empty());
    CHECK(write_file(store.path(), "some other file") && !store.remove_before(1000) && store.add({ .created_ms = 1, .text = "saved" }));
    CHECK(store.take_problem().starts_with("Could not clean up old history: "));
    CHECK(write_file(store.path(), "some other file") && !store.remove_before(1000) && store.add({ .created_ms = 1, .text = "saved" }));
    CHECK(store.remove_before(1000) && store.take_problem().empty() && store.open()->totals().entries == 0);
}
TEST("a history that is damaged in the middle") {
    const TempFolder  dir;
    const std::string p = dir / "h.cexlog";
    CHECK(add(p, { { .text = "one" }, { .text = "two" }, { .text = "three" }, { .text = "four" } }));
    std::string text = *read_file(p);
    const auto  at   = text.find(" two ");
    CHECK(at != text.npos);
    for (size_t i = at - 88; i < at; ++i) text[i] = '\x7f';  // The record of "two".
    CHECK(write_file(p, text));
    CHECK(find(p, "") == V{ "four", "three" });
    CHECK(History::rewrite(p, [](Entry & e) { return e.text != "three"; }));
    CHECK(find(p, "") == V{ "four", "one" });
    CHECK(add(p, { { .text = "five" } }) && History::open(p)->find("five", 1)[0].id == 5);
}
TEST("two processes change the history at the same time") {
    const TempFolder  dir;
    const std::string c = dir / "c.cexlog";
    for (int k = 0; k < 4; ++k)
        if (::fork() == 0) {
            for (int i = 0; i < 25; ++i) {
                const std::string text = std::format("p{} n{}", k, i);
                if (!add(c, { { .text = text } })) ::_exit(1);
                if (i % 5 == 4 && !History::rewrite(c, [](Entry &) { return true; })) ::_exit(2);
            }
            ::_exit(0);
        }
    for (int k = 0, status = 0; k < 4; ++k) CHECK(::wait(&status) > 0 && status == 0);
    const auto found = find(c, "", 1000);
    CHECK_EQ(std::set(found.begin(), found.end()).size(), 100u);
}

}  // namespace cex
