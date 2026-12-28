#include "store_commands.hpp"

#include <algorithm>
#include <memory>

namespace cex {
namespace {

// The names in Hex 4 that are different here.
std::string_view setting_name(std::string_view key) { return key == "scope_style" ? "scope" : key; }

// All settings except the text rules of the user.
std::string settings_json(const Settings & s) {
    json::Writer w;
    w.open()("model", file_name(s.model_path))("scope_style", name_of(s.scope));
    for_each_field<Settings>([&](const auto & f) {
        if constexpr (!detail::kIsVector<std::remove_cvref_t<decltype(s.*f.member)>>) to_json(w.key(f.name), s.*f.member);
    });
    return w.close().text();
}

// "scope hex-ember" and "set scope hex-ember" do the same.
void add_setting(Commands & commands, SettingsStore & settings, std::string_view name, std::string_view key) {
    commands.on(name, [&settings, name, key](std::string value) -> Reply {
        const auto now = change_setting(settings, key, value);
        return now ? Reply(std::format("ok {}={}", name, *now)) : now;
    });
}

}  // namespace

Reply change_setting(SettingsStore & settings, std::string_view key, std::string_view text) {
    Result<>   valid;
    const auto saved = settings.update([&](Settings & s) { valid = set_setting(s, key, text); });
    if (!valid) return std::unexpected(valid.error());
    if (!saved) return fail("failed to save setting: {}", saved.error().message);
    return setting_text(*settings, key).value_or("");
}
Result<int64_t> parse_id(std::string_view words) {
    const auto id = parse_number<int64_t>(trim(words));
    return id && *id > 0 ? Result<int64_t>(*id) : fail("invalid id");
}

std::string word_changes(std::string_view before, std::string_view after) {
    constexpr size_t kMax = 128;
    auto             a = split_words(before), b = split_words(after);
    a.resize(std::min(a.size(), kMax));
    b.resize(std::min(b.size(), kMax));
    // same[i][j]: how many words `a` from i and `b` from j have in common, in order.
    std::vector<std::vector<int>> same(a.size() + 1, std::vector<int>(b.size() + 1));
    for (size_t i = a.size(); i-- > 0;)
        for (size_t j = b.size(); j-- > 0;) same[i][j] = a[i] == b[j] ? same[i + 1][j + 1] + 1 : std::max(same[i + 1][j], same[i][j + 1]);
    std::vector<std::string> out;
    for (size_t i = 0, j = 0; i < a.size() || j < b.size();) {
        if (i < a.size() && j < b.size() && a[i] == b[j]) out.emplace_back(a[i]), ++i, ++j;
        else if (j == b.size() || (i < a.size() && same[i + 1][j] >= same[i][j + 1])) out.push_back(std::format("[-{}]", a[i++]));
        else out.push_back(std::format("[+{}]", b[j++]));
    }
    return join(out, " ");
}

void add_store_commands(Commands & commands, SettingsStore & settings, HistoryStore & history) {
    commands.on("get", [&](std::string key) -> Reply { return key.empty() ? fail("missing key") : Reply(setting_text(*settings, setting_name(key)).value_or("")); });
    commands.on("set", [&](std::string words) -> Reply {
        const size_t           space = words.find(' ');
        const std::string_view key = std::string_view(words).substr(0, space), value = space == words.npos ? "" : trim(std::string_view(words).substr(space));
        if (value.empty()) return fail("usage: set <key> <value>");
        const auto now = change_setting(settings, setting_name(key), value);
        return now ? Reply(std::format("ok {}={}", key, *now)) : now;
    });
    commands.on("settings --json|settings json", [&] { return Reply(settings_json(*settings)); });
    add_setting(commands, settings, "scope", "scope");
    add_setting(commands, settings, "motion", "hud_motion");
    commands.on("height", [&](std::string words) -> Reply {
        const auto height = parse_double(words);
        if (!height) return fail("invalid height (expected 26|28|30)");
        const auto now = change_setting(settings, "hud_height", *height < 27 ? "26" : *height < 29 ? "28" : "30");
        return now ? Reply("ok height=" + *now) : now;
    });
    commands.on("snippets", [&](std::string rules) -> Reply {
        const auto now = change_setting(settings, "snippets", rules);
        return now ? Reply(std::format("ok snippets={}", settings->snippets.size())) : now;
    });

    commands.on("history", [&](std::string query) -> Reply {
        const auto h = history.open();
        if (!h) return std::unexpected(h.error());
        const auto  found = h->find(query, 10);
        std::string out   = std::format("count={}\n", found.size());
        for (const Entry & e : found) std::format_to(std::back_inserter(out), "#{} ({}ms) {}\n", e.id, e.asr_ms, e.text);
        return out;
    });
    commands.on("clear-history", [&]() -> Reply {
        const auto h = history.open();
        if (!h) return std::unexpected(h.error());
        const auto count = h->totals().entries;
        const auto done  = history.clear();
        return done ? Reply(std::format("ok cleared {}", count)) : std::unexpected(done.error());
    });
    commands.on("stats", [&]() -> Reply {
        const auto h = history.open();
        if (!h) return std::unexpected(h.error());
        const auto t = h->totals();
        return std::format("dictations={} words={} wpm={} saved_sec={} audio_kb={}", t.entries, t.words, t.words_per_minute(), t.seconds_saved(settings->typing_wpm), t.audio_bytes / 1024);
    });
    // Finds the dictation, and then runs `f`.
    const auto on_entry = [&](std::string_view name, auto f) {
        commands.on(name, [&history, f](std::string words) -> Reply {
            const auto id = parse_id(words);
            if (!id) return std::unexpected(id.error());
            const auto h = history.open();
            if (!h) return std::unexpected(h.error());
            const auto e = h->get(*id);
            return e ? f(*e) : fail("not found");
        });
    };
    on_entry("diff", [](const Entry & e) { return Reply(word_changes(e.raw.empty() ? e.text : e.raw, e.text)); });
    on_entry("delete", [&history](const Entry & e) {
        const auto done = history.remove(e.id);
        return done ? Reply(std::format("ok deleted #{}", e.id)) : std::unexpected(done.error());
    });
    on_entry("undo", [&history](const Entry & e) -> Reply {
        if (!e.can_undo()) return fail("nothing to undo");
        const auto done = history.undo(e.id);
        return done ? Reply(std::format("ok restored #{}", e.id)) : std::unexpected(done.error());
    });
    // `cex` changed the files.
    commands.on("reload", [&] { return settings.reload(), history.changed(), Reply("ok reload"); });
}

void add_state_commands(Commands & commands, const SettingsStore & settings, Fn<AppState()> state) {
    const auto shared    = std::make_shared<const Fn<AppState()>>(std::move(state));
    const auto headphone = [](int rate) { return rate == 8000 || rate == 16'000; };  // The bad sound of a Bluetooth headset with an open microphone.
    commands.on("state|inspect", [&settings, shared, headphone] {
        const AppState n = (*shared)();
        const auto     s = [&](std::string_view key) { return setting_text(*settings, key).value_or(""); };
        return Reply(std::format("mode={} draft_ready={} scope={} motion={} height={} visible={} history_open={} asr={} audio_sr={} hfp={} sfx={} media={} paste_last={} live_preview={} secure={} pause={}", n.mode,
                                 n.draft_ready, s("scope"), s("hud_motion"), s("hud_height"), n.hud_visible, n.window_open, n.asr, n.sample_rate, headphone(n.sample_rate), s("sfx_preset"),
                                 s("while_dictating_media"), s("paste_last_hotkey"), s("live_preview"), n.secure_input, n.pause));
    });
    commands.on("state --json|state json", [&settings, shared, headphone] {
        const AppState n = (*shared)();
        json::Writer   w;
        w.open()("mode", n.mode)("scope", name_of(settings->scope))("motion", name_of(settings->hud_motion))("height_pt", settings->hud_height)("visible", n.hud_visible)("history_open", n.window_open);
        w("asr", n.asr)("model", n.model)("audio_sr", n.sample_rate)("hfp", headphone(n.sample_rate))("secure_input", n.secure_input)("pause_state", n.pause)("cleanup_ready", n.cleanup_ready);
        return Reply(w.close().text());
    });
}

void add_dictation_commands(Commands & commands, DictationHooks hooks) {
    using enum DictationHooks::Phase;
    const auto h     = std::make_shared<const DictationHooks>(std::move(hooks));
    const auto start = [h]() -> Reply {
        if (h->quitting()) return fail("shutting down");
        if (h->now() != idle) return "ok already-active";
        return h->start(), "ok starting";
    };
    commands.on("start", start);
    commands.on("stop", [h]() -> Reply { return h->now() == recording ? (h->stop(), "ok stopping") : "ok idle"; });
    commands.on("toggle", [h, start]() -> Reply { return h->now() == recording ? (h->stop(), Reply("ok stopping")) : start(); });
    commands.on("cancel", [h]() -> Reply {
        const bool active = h->now() != idle;
        return h->cancel(), active ? "ok cancelling" : "ok idle";
    });
    commands.on("quit", [h]() -> Reply { return h->quit() ? "ok quit" : "ok quitting-after-idle"; });
    commands.on("mode|level|transcribe", [](std::string) -> Reply { return fail("unsupported in live mode (use --headless-daemon for mode/level/transcribe)"); });
}

}  // namespace cex
