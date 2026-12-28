#include "base/json.hpp"
#include "check.hpp"
#include "store/history.hpp"
#include "store/settings.hpp"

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
