#include "pipeline.hpp"
#include "steps.hpp"
#include "stop_phrase.hpp"
#include "unicode.hpp"
#include "vocabulary.hpp"

#include <algorithm>
#include <array>

namespace cex {
namespace {

using namespace std::string_view_literals;

// --- Modes ---

std::string_view without_app(std::string_view name) {
    name = trim(name);
    return name.size() > 4 && ends_ascii(name, ".app") ? name.substr(0, name.size() - 4) : name;
}
bool matches_app(std::string_view entry, const TextTarget & target) {
    entry = trim(entry);
    const auto name = without_app(entry), id = trim(target.bundle_id);
    if (entry.empty()) return false;
    if (!target.app.empty() && equal_folded(name, without_app(target.app))) return true;
    if (equal_ascii(entry, id) || equal_ascii(name, id)) return true;
    // A part of the id is enough only for an entry that looks like an id: "Mail" is not "ch.protonmail.desktop".
    return (target.app.empty() || entry.contains('.')) && find_ascii(id, entry) != id.npos;
}

bool is_chat(std::string_view bundle_id) {
    constexpr std::array kChats{ "com.apple.mobilesms"sv, "com.tinyspeck.slackmacgap"sv, "com.hnc.discord"sv, "ru.keepcoder.telegram"sv, "net.whatsapp.whatsapp"sv };
    return one_of(trim(bundle_id), kChats);
}
bool sends_after_paste(const Settings & s, std::string_view bundle_id) {
    return !bundle_id.empty() && std::ranges::any_of(s.auto_submit_apps, [&](const auto & app) { return same_app(app, bundle_id); });
}

// --- Steps with a condition ---

void format(std::string & t, const Settings & s) {
    steps::collapse_spaces(t);
    steps::fix_sentences(t);
    if (steps::replace(t, steps::rules_of(s.replacements, s.vocabulary))) steps::collapse_spaces(t);
}
// Runs `change` on the text without the space at the start, and puts the space back.
void keep_space(std::string & t, auto change) {
    const bool space = t.starts_with(' ');
    if (space) t.erase(0, 1);
    change();
    if (space && !t.empty()) t.insert(0, 1, ' ');
}
void run_commands(std::string & t, const Settings & s) {
    steps::trim_ends(t);
    if (steps::expand_snippets(t, s.snippets)) return;
    if (!s.commands_enabled) return;
    // "Newline" is also a normal word, so it is a command only if the user says nothing else.
    if (steps::is_command(t, "newline")) t = "\n";
    else steps::apply_commands(t);
}

}  // namespace

std::string host_of(std::string_view url) {
    if (std::ranges::any_of(url, [](char c) { return static_cast<unsigned char>(c) <= ' ' || c == 0x7F; })) return {};
    if (const size_t scheme = url.find("://"); scheme != url.npos && url.find_first_of("/?#") > scheme) {
        if (!equal_ascii(url.substr(0, scheme), "https") && !equal_ascii(url.substr(0, scheme), "http")) return {};
        url.remove_prefix(scheme + 3);
    }
    url = url.substr(0, url.find_first_of("/?#\\"));
    if (const size_t user = url.rfind('@'); user != url.npos) url.remove_prefix(user + 1);
    if (url.starts_with('[')) {  // IPv6
        const size_t end = url.find(']');
        if (end == url.npos || (end + 1 < url.size() && url[end + 1] != ':')) return {};
        url = url.substr(0, end + 1);
    } else {
        url = url.substr(0, url.find(':'));
    }
    while (url.ends_with('.')) url.remove_suffix(1);
    if (url.size() > 4 && starts_ascii(url, "www.")) url.remove_prefix(4);
    return lower_ascii(url);
}

const Mode & mode_for(const Settings & s, const TextTarget & target) {
    static const Mode kNoMode, kDefault{ .id = "global", .name = "Global", .global = true };
    const auto &      modes = s.dictation_modes;
    if (!s.app_modes_enabled || (modes.size() == 1 && modes[0] == kDefault)) return kNoMode;

    const Mode * best = nullptr;
    size_t       size = 0;
    for (const std::string page = host_of(target.host); const Mode & m : modes) {
        for (const auto & entry : m.hosts) {
            const auto host = host_of(entry);
            if (host.empty() || page.empty()) continue;
            if (host == page) return m;
            if (host.starts_with('.') && host.size() > std::max<size_t>(size, 1) && page.ends_with(host)) best = &m, size = host.size();
        }
    }
    if (best) return *best;
    for (const Mode & m : modes)
        if (std::ranges::any_of(m.apps, [&](const auto & app) { return matches_app(app, target); })) return m;
    const auto global = std::ranges::find(modes, true, &Mode::global);
    return global == modes.end() ? kNoMode : *global;
}

std::string prepare_transcript(std::string_view raw) { return repair_utf8(trim(raw)); }

std::string plain_transcript(std::string_view raw, const Settings & s) {
    auto t = repair_utf8(raw);
    format(t, s);
    steps::capitalize(t);
    return t;
}

TextAction finish_transcript(std::string_view cleaned, const Settings & s, const Mode & mode, const TextTarget & target, const Continuation * before, uint64_t activity,
                             const StopPhrase * stop) {
    std::string t(cleaned);
    format(t, s);
    if (before && before->activity == activity && before->bundle_id == target.bundle_id && !before->text.empty()) steps::continue_dictation(t, before->text);
    else steps::capitalize(t);
    if (stop && stop->heard()) stop->remove_from(t);

    if (s.commands_enabled && (steps::is_command(t, "scratch that") || steps::is_command(t, "undo last dictation"))) return { .kind = TextAction::Kind::undo };
    keep_space(t, [&] { run_commands(t, s); });
    if (t.starts_with(" \n") || t.starts_with("  ")) t.erase(0, 1);  // A command or a snippet that starts with its own space.
    if (!s.commands_enabled && s.cleanup_enabled) steps::apply_quotes(t);
    if (s.spoken_symbols_enabled) steps::apply_symbols(t);

    if (s.screen_vocab_enabled) write_screen_words(t, target.screen_words);
    if (s.app_modes_enabled && is_chat(target.bundle_id)) steps::drop_chat_period(t);
    if (s.ax_continuation_enabled && !t.starts_with(' ')) steps::continue_at_caret(t, target.before_caret);

    if (s.spoken_formatting_enabled && !s.commands_enabled) steps::apply_commands(t);
    if (s.filler_words_enabled) steps::remove_fillers(t);
    if (s.tech_words_enabled) steps::write_tech_words(t);
    if (s.strip_trailing_period) steps::drop_period(t);
    if (s.signature_enabled) steps::sign(t, s.signature_text, s.signature_same_line);
    if (t.empty()) return { .kind = TextAction::Kind::nothing };

    TextAction action{ .text = t, .send = mode.send || sends_after_paste(s, target.bundle_id), .record = std::move(t) };
    keep_space(action.text, [&] {
        if (mode != Mode{}) {
            if (steps::replace(action.text, steps::rules_of(mode.replacements))) steps::collapse_spaces(action.text);
            steps::apply_style(action.text, mode.style, mode.cjk_spacing);
        }
        if (s.commands_enabled) steps::run_text_commands(action.text, s.personal_commands);
    });
    if (action.text.empty()) action.kind = TextAction::Kind::nothing;
    return action;
}

void insert_clipboard(std::string & text, const Settings & s, const Fn<std::string()> & clipboard) {
    steps::Rule rule{ trim_spaces(s.clipboard_phrase_text), {} };
    if (!s.clipboard_phrase_enabled || count_words(rule.find) < 2 || !steps::contains(text, rule)) return;
    const std::string copied = clipboard();
    const auto        middle = trim_spaces(copied);
    if (middle.empty() || middle.size() > 16'384) return;
    const std::string quoted = std::format("\"{}\"", middle);
    rule.with = quoted;
    steps::replace(text, std::span(&rule, 1));
}

bool has_words(std::string_view text) {
    for (size_t i = 0; i < text.size();)
        if (is_alnum(next_char(text, i))) return true;
    return false;
}

}  // namespace cex
