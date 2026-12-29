// The rules for the text, the JSON of the API, and the import from Hex.
#include "tools.hpp"

#include "../base/files.hpp"
#include "../base/paths.hpp"
#include "../capture/store.hpp"
#include "../meetings/commands.hpp"
#include "../migrate/hex.hpp"
#include "../net/api.hpp"
#include "../net/store_commands.hpp"
#include "../text/pipeline.hpp"
#include "../text/steps.hpp"
#include "../text/unicode.hpp"
#include "../text/vocabulary.hpp"
#include "../update/updater.hpp"

#include <ranges>

namespace cex::cli {
namespace {

// The files of the app.
struct Data {
    SettingsStore settings{ data_path("settings.json") };
    HistoryStore  history{ data_path("history.cexlog"), data_path("recordings") };
};

CommandResult usage(std::string_view command, std::string_view actions) { return { 2, {}, std::format("usage: cex {} <{}>\n", command, actions) }; }

// Saves a change of the rules and prints `text`.
CommandResult save(Data & data, std::string_view what, Fn<void(Settings &)> change, const Fn<std::string(const Settings &)> & text) {
    if (!data.settings.update(std::move(change))) return failed("failed to save {}", what);
    tell_app();
    return say("{}", text(*data.settings));
}

}  // namespace

CommandResult vocab(Args & args) {
    const bool   json   = args.flag("--json");
    const auto   words  = args.rest();
    const auto   action = words.empty() ? "" : words[0];
    Data         data;
    const auto & all    = data.settings->vocabulary;
    const auto   add    = [&](std::span<const Term> more, const Fn<std::string(const Settings &)> & text) {
        return save(data, "vocabulary", [&](Settings & s) { merge_terms(s.vocabulary, more), remove_doubles(s.replacements, s.vocabulary); }, text);
    };
    if (action == "export-csv") return { 0, print_csv(data.settings->vocabulary), {} };
    if (action == "export-hexwords") return say("{}", print_hexwords(data.settings->vocabulary));
    if (action == "import-csv" || action == "import-hexwords") {
        if (words.size() < 2) return wrong("expected <file>");
        const auto text = read_file(std::string(words[1]), 16 << 20);
        if (!text) return failed(text.error());
        if (!valid_utf8(*text)) return failed("{} is not a text in UTF-8", words[1]);
        const auto terms = action == "import-csv" ? parse_csv(*text) : parse_hexwords(*text);
        if (!terms) return failed(terms.error());
        return add(*terms, [&](const Settings & s) { return std::format("imported={} total={}", terms->size(), s.vocabulary.size()); });
    }
    const auto total = [](const Settings & s) { return std::format("total={}", s.vocabulary.size()); };
    if (action == "add") {
        Term term = make_term(words.size() < 2 ? "" : words[1]);
        if (term.term.empty()) return wrong("expected <term> [sounds_like...]");
        for (const auto sound : words | std::views::drop(2)) term.sounds_like.emplace_back(sound);
        return add({ &term, 1 }, total);
    }
    if (action == "list") {
        const auto line = [](const Term & t) { return t.term + (t.sounds_like.empty() ? "" : "\t" + sounds_text(t)); };
        return json ? say("{}", to_json(data.settings->vocabulary)) : say("{}", all.empty() ? "The vocabulary is empty." : join(all | std::views::transform(line), "\n"));
    }
    if (action == "remove") {
        if (words.size() != 2) return wrong("expected <term>");
        const auto is_it = [&](const Term & t) { return equal_folded(t.term, trim(words[1])); };
        if (std::ranges::none_of(all, is_it)) return failed("the vocabulary has no term '{}'", words[1]);
        return save(data, "vocabulary", [&](Settings & s) { std::erase_if(s.vocabulary, is_it); }, total);
    }
    if (action == "add-cmd") {
        if (words.size() < 4) return wrong("expected <id> <trigger> <replacement>");
        return save(data, "personal commands", [&](Settings & s) { s.personal_commands.push_back({ std::string(words[1]), std::string(words[2]), std::string(words[3]) }); },
                    [](const Settings & s) { return std::format("commands={}", s.personal_commands.size()); });
    }
    return usage("vocab", "list|add|remove|add-cmd|export-csv|import-csv|export-hexwords|import-hexwords");
}

CommandResult modes(Args & args) {
    const auto   words   = args.rest();
    const auto   action  = words.empty() ? "list" : words[0];
    const auto   word    = [&](size_t i) { return i < words.size() ? words[i] : std::string_view(); };
    const auto   style   = parse_name<Style>(lower_ascii(trim(word(1))));
    const auto   invalid = [] { return wrong("invalid style (verbatim|polished|casual|notes)"); };
    Data         data;
    const auto & all = data.settings->dictation_modes;
    if (action == "list") {
        constexpr std::string_view kLabels[] = { "Verbatim", "Polished", "Casual", "Notes" };
        std::string                lines;
        for (const Mode & m : all) std::format_to(std::back_inserter(lines), "{}\t{}\t{}\t{}\tglobal={}\n", m.id, m.name, name_of(m.style), kLabels[std::to_underlying(m.style)], m.global);
        return { 0, std::move(lines), {} };
    }
    if (action == "match") {
        const std::string app(word(1)), url(word(2));
        // Without a name of the app, a part of the id is enough: "Mail" finds "com.apple.mail".
        const Mode *      mode = &mode_for(*data.settings, { .bundle_id = app, .host = url });
        // The pipeline has a short way for modes that the user did not change.
        if (const auto global = std::ranges::find(all, true, &Mode::global); mode->id.empty() && global != all.end()) mode = &*global;
        return mode->id.empty() ? say("none\thost={}", host_of(url)) : say("{}\t{}\thost={}", mode->id, name_of(mode->style), host_of(url));
    }
    if (action == "set-style" || action == "cycle-style") {
        if (action == "set-style" && !style) return invalid();
        return save(data, "dictation modes", [&](Settings & s) {
            if (s.dictation_modes.empty()) s.dictation_modes = Settings{}.dictation_modes;
            Style & now = s.dictation_modes[0].style;
            now         = style && action == "set-style" ? *style : static_cast<Style>((std::to_underlying(now) + 1) % kNames<Style>.size());
        }, [](const Settings & s) { return std::string(name_of(s.dictation_modes[0].style)); });
    }
    if (action == "preview") {
        if (words.size() < 3) return wrong("expected <style> <text>");
        if (!style) return invalid();
        std::string text(words[2]);
        steps::apply_style(text, *style, true);
        return say("{}", text);
    }
    return usage("modes", "list|match|set-style|cycle-style|preview");
}

CommandResult api(Args & args) {
    const auto query    = args.value("--q").value_or("");
    const auto asked    = args.value("--limit", parse_typed<size_t>, "a number").value_or(0);
    const auto limit    = asked ? std::min(asked, kApiMaxLimit) : kApiLimit;
    const auto folder   = args.value("--dir");
    const auto manifest = args.value("--manifest"), current = args.value("--current");
    const auto action   = args.word().value_or("capabilities");
    if (const auto why = args.mistake()) return wrong(*why);

    Data data;
    if (action == "capabilities") return say("{}", kApiCapabilities);
    if (action == "history-json") {
        const auto text = dictations_json(data.history, query, limit);
        return text ? say("{}", *text) : failed(text.error());
    }
    if (action == "meetings-json") {
        auto library = MeetingLibrary::standard(*data.settings);
        if (folder) library.root = *folder;
        return say("{}", meetings_json(meeting_list(library, true, limit)));
    }
    if (action == "update-check") {
        const auto   text = check_release_file(manifest ? std::string(*manifest) : data_path("updater/release.json"), current.value_or(kVersion));
        json::Writer error;
        if (!text) error.open()("ok", false)("error", text.error().message).close();
        return { text ? 0 : 1, (text ? *text : error.text()) + '\n', {} };
    }
    return usage("api", "capabilities|history-json|meetings-json|update-check");
}

CommandResult import_hex(Args & args) {
    const bool dry    = args.flag("--dry-run");
    const auto folder = args.word();
    if (const auto why = args.mistake()) return wrong(*why);
    const auto folders = folder ? std::vector{ std::string(*folder) } : hex_folders();

    HexData       hex = read_hex(folders);
    CommandResult r;
    const auto    error = [&](std::string_view why) { r.code = 1, r.err += std::format("error: {}\n", why); };
    if (!hex.has_settings && !hex.has_history && !hex.meetings)
        return failed("neither settings.json nor history.json found in {}", folders.empty() ? environment("HEX_APPLICATION_SUPPORT_DIR", support_path("hex")) : join(folders, " and "));
    if (dry) return say("{}", hex.summary());
    // The history can be good if the settings are damaged.
    if (!hex.settings_error.empty()) error(std::exchange(hex.settings_error, {}));

    Data       data;
    const auto done = import_hex(hex, data.settings, data.history, [&] { return CaptureStore(data.settings).root(); });
    if (!done) return error(done.error().message), r;
    tell_app();
    if (!done->history_error.empty()) error(done->history_error);
    if ((hex.routes || hex.routing) && !done->routes) error("could not write annotation-router/config.json");

    if (done->has_history ? done->history_error.empty() : r.code == 0) {
        r.out = std::format("imported: {} replacements", done->replacements);
        if (done->terms) r.out += std::format(", {} vocabulary term{}", done->terms, done->terms == 1 ? "" : "s");
        if (done->modes) r.out += std::format(", {} modes", done->modes);
        if (done->hotkey) r.out += ", dictation shortcut";
        if (done->routes) r.out += std::format(", {} routing rules", *done->routes);
        if (const auto files = done->files(); !files.empty()) r.out += ", " + files;
        if (done->approval) r.out += ", the approval of the scripts";
        r.out += done->has_history ? std::format(", {} transcripts (skipped {} duplicates, {} cancelled, {} empty)\n", done->transcripts, done->duplicates, done->cancelled, done->empty)
                                   : " (no history.json found)\n";
    }
    if (!done->skipped.empty()) r.out += std::format("skipped (unsupported): {}\n", list_skipped(done->skipped, 32));
    return r;
}

}  // namespace cex::cli
