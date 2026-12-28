#include "phrases.hpp"

#include "../base/json.hpp"
#include "../base/text.hpp"

#include <algorithm>
#include <span>

namespace cex::listen {
namespace {

using Phrases = std::span<const std::pair<std::string_view, Intent>>;
using Entry   = Phrases::value_type;

constexpr Entry kEverywhere[] = {
    { "stop listening", Mode::standby },          { "hex stop", Mode::standby },           { "hex game mode", Mode::board },
    { "hex dictation mode", Mode::dictation },    { "hex open code mode", Mode::opencode }, { "hex opencode mode", Mode::opencode },
};
constexpr Entry kDictation[] = {
    { "all right, submit", Action::submit },  { "all right submit", Action::submit },    { "alright, submit", Action::submit },
    { "alright submit", Action::submit },     { "back to open code", Mode::opencode },   { "back to opencode", Mode::opencode },
};
constexpr Entry kModes[] = {
    { "game mode", Mode::board }, { "dictation mode", Mode::dictation }, { "open code mode", Mode::opencode }, { "opencode mode", Mode::opencode },
};
// The next two tables hold for the board and for the list of sessions.
constexpr Entry kSurfaces[] = {
    { "game mode", Mode::board },            { "back to the board", Mode::board },       { "back to the game", Mode::board },
    { "show the game", Mode::board },        { "open code mode", Mode::opencode },       { "opencode mode", Mode::opencode },
    { "show sessions", Mode::opencode },     { "open sessions", Mode::opencode },        { "back to open code", Mode::opencode },
    { "back to opencode", Mode::opencode },  { "show me the session list", Mode::opencode }, { "show me my sessions", Mode::opencode },
    { "show the session list", Mode::opencode },
};
// Words that sound like a direction are commands only alone, on the board.
constexpr Entry kBoard[] = {
    { "up", Action::up },       { "down", Action::down },    { "left", Action::left },  { "lefts", Action::left },  { "right", Action::right },
    { "write", Action::right }, { "wright", Action::right }, { "rite", Action::right }, { "rights", Action::right },
};
constexpr Entry kSessions[] = {
    { "next", Action::next },           { "next session", Action::next },    { "previous", Action::previous },       { "previous session", Action::previous },
    { "start a draft", Mode::dictation }, { "start typing", Mode::dictation }, { "open the composer", Mode::dictation },
};

constexpr Intent find(Phrases table, std::string_view key) {
    const auto it = std::ranges::find(table, key, &Entry::first);
    return it == table.end() ? Intent() : it->second;
}
Intent surface_command(Mode mode, std::string_view key) {
    if (mode != Mode::board && mode != Mode::opencode) return {};
    if (const Intent i = find(kSurfaces, key)) return i;
    return find(mode == Mode::board ? Phrases(kBoard) : Phrases(kSessions), key);
}

// The words of a sentence that nobody understood yet.
struct Words {
    std::span<const std::string_view> left;

    [[nodiscard]] bool             empty() const { return left.empty(); }
    [[nodiscard]] std::string_view at(size_t i) const { return i < left.size() ? left[i] : std::string_view(); }
    // Takes these words if they are next.
    bool take(std::initializer_list<std::string_view> words) {
        if (left.size() < words.size() || !std::ranges::equal(words, left.first(words.size()))) return false;
        left = left.subspan(words.size());
        return true;
    }
    template <size_t N> bool take_one(const std::string_view (&words)[N]) {
        if (empty() || !std::ranges::contains(words, left[0])) return false;
        left = left.subspan(1);
        return true;
    }
};

constexpr std::string_view kGo[]    = { "go", "move", "walk", "step" };
constexpr std::string_view kUnits[] = { "times", "time", "spaces", "space", "steps", "step", "pads", "pad" };
constexpr std::string_view kFillers[] = { "oh", "okay", "ok", "uh", "um", "hey", "please", "sorry", "now", "so", "well", "wait", "let's", "lets" };
constexpr size_t           kMaxSteps = 12, kMaxText = 256;

size_t count_of(std::string_view word) {
    constexpr std::string_view kCounts[] = { "one", "two", "three", "four", "five", "six", "seven", "eight" };
    if (word.size() == 1 && word[0] >= '1' && word[0] <= '8') return static_cast<size_t>(word[0] - '0');
    const auto it = std::ranges::find(kCounts, word);
    return it == std::end(kCounts) ? 0 : static_cast<size_t>(it - kCounts) + 1;
}
size_t repeats_of(std::string_view word) {
    return word == "once" ? 1 : word == "twice" || word == "2x" ? 2 : word == "thrice" || word == "3x" ? 3 : 0;
}

// "Oh sorry, can you ..." does not change the command.
void skip_lead_in(Words & w) {
    for (int budget = 4; budget > 0;) {
        if (w.take_one(kFillers)) budget -= 1;
        else if (w.at(0) == "i" && std::ranges::contains(kGo, w.at(1))) w.take({ "i" }), budget -= 1;
        else if (w.take({ "can", "you" }) || w.take({ "could", "you" })) budget -= 2;
        else if (w.take({ "go", "ahead", "and" })) budget -= 3;
        else return;
    }
}

}  // namespace

std::string phrase_key(std::string_view text) {
    text = trim(text);
    while (!text.empty() && std::string_view(".?!,").contains(text.back())) text.remove_suffix(1);
    return lower_ascii(text);
}

Intent intent_of(Mode mode, std::string_view text) {
    if (mode == Mode::captions) return {};
    // The user can call the app by both names.
    const std::string key = replace_all(phrase_key(text), "cex", "hex");
    if (key.empty()) return {};
    if (const Intent i = find(kEverywhere, key)) return i;
    if (mode == Mode::dictation) {
        const Intent i = find(kDictation, key);
        return i ? i : Action::dictate;
    }
    if (const Intent i = find(kModes, key)) return i;
    if (mode == Mode::standby) return {};
    if (key.starts_with("ask hex ") || key.starts_with("ask the agent ") || key.starts_with("make me a shortcut ") || key == "check on it later") return Action::ask;
    if (mode == Mode::opencode && key == "scroll up") return Action::scroll_up;
    if (mode == Mode::opencode && key == "scroll down") return Action::scroll_down;
    if (key == "lefts" || key == "rights") return {};  // They need a number: "two rights".
    return surface_command(mode, key);
}

std::optional<Lexicon> Lexicon::parse(std::string_view text) {
    const auto root = json::parse_strict(text);
    if (!root || !root->object()) return {};
    bool       ok   = true;
    const auto list = [&ok](const json::Value & v, std::string_view key) -> const json::Array & {
        const json::Value * member = v.find(key);
        ok &= !member || member->array();
        return v.list(key);
    };
    const auto strings = [&ok, &list](const json::Value & v, std::string_view key) {
        std::vector<std::string> out;
        for (const auto & item : list(v, key)) item.string() ? out.push_back(*item.string()) : void(ok = false);
        return out;
    };
    Lexicon out;
    for (const auto & m : list(*root, "motions")) out.motions.push_back({ m.str("id"), strings(m, "say") });
    out.hints = strings(*root, "hints");
    return ok && out.valid() ? std::optional(std::move(out)) : std::nullopt;
}

bool Lexicon::valid() const {
    if (motions.size() > 24 || hints.size() > 64) return false;
    std::vector<std::string_view> ids, names;
    for (const auto & [id, say] : motions) {
        if (!id.starts_with("game.") || id.size() < 6 || id.size() > 36 || say.empty() || say.size() > 8) return false;
        if (!std::ranges::all_of(id.substr(5), [](char c) { return c == '_' || (c >= 'a' && c <= 'z'); }) || std::ranges::contains(ids, id)) return false;
        for (const auto & word : say)
            if (word.empty() || word.size() > 48 || word != phrase_key(word) || intent_of(Mode::board, word) || std::ranges::contains(names, word)) return false;
        ids.push_back(id);
        names.append_range(say);
    }
    return std::ranges::all_of(hints, [](const std::string & h) { return h.size() >= 2 && h.size() <= 64 && h.find_first_of("\n\t\r") == h.npos; });
}

Intent Lexicon::command(Mode mode, std::string_view phrase) const {
    if (mode == Mode::board)
        for (size_t i = 0; i < motions.size(); ++i)
            if (std::ranges::contains(motions[i].say, phrase)) return Intent::move(i);
    return surface_command(mode, phrase);
}

std::vector<Intent> Lexicon::plan(Mode mode, std::string_view text, bool continuation) const {
    if (const Intent single = intent_of(mode, text)) return { single };
    if ((mode != Mode::board && mode != Mode::opencode) || text.size() > kMaxText) return {};
    std::string clean = lower_ascii(text);
    for (const std::string_view mark : { ",", ".", "!", "?", ":", ";", "–", "—" }) clean = replace_all(clean, mark, " ");
    const auto words = split_words(clean);
    Words      w{ words };
    skip_lead_in(w);

    std::vector<Intent> steps;
    while (!w.empty()) {
        if (mode == Mode::dictation) return {};  // The user dictates after this command, so more words are not commands.
        if (!steps.empty() || continuation) w.take({ "and" }), w.take({ "then" });
        if (w.take_one(kGo)) w.take({ "to", "the" });
        else if (w.take({ "do" })) w.take({ "a" });

        const std::string_view first = w.at(0);
        size_t                 count = first == "double" ? 2 : first == "triple" ? 3 : first == "a" && !steps.empty() ? 1 : count_of(first);
        if (first == "to" && w.at(1) == "rights") count = 2;  // The recognizer hears "to rights" for "two rights".
        if (count) w.left = w.left.subspan(1);

        // The longest command wins: "next session" and not "next".
        Intent      action;
        size_t      length = 0;
        std::string phrase;
        for (size_t i = 0; i < std::min<size_t>(w.left.size(), 6); ++i) {
            if (i) phrase += ' ';
            phrase += w.left[i];
            if (const Intent found = command(mode, phrase)) action = found, length = i + 1;
        }
        if (!action || (!count && (w.at(0) == "rights" || w.at(0) == "lefts"))) return {};
        w.left = w.left.subspan(length);

        size_t after = repeats_of(w.at(0));
        if (after) {
            w.left = w.left.subspan(1);
        } else if (std::ranges::contains(kUnits, w.at(1))) {
            after = count_of(w.at(0));
            if (!after) return {};
            w.left = w.left.subspan(2);
        }
        if ((count && after) || ((count || after) && !action.repeatable())) return {};
        count = std::max<size_t>(count + after, 1);
        if (steps.size() + count > kMaxSteps) return {};
        steps.insert(steps.end(), count, action);
        if (action.action == Action::mode) mode = action.mode;
    }
    return steps;
}

std::string Lexicon::name_of(Intent i) const {
    return i.action == Action::motion ? motions[i.motion].id : std::string(i.action == Action::mode ? cex::name_of(i.mode) : cex::name_of(i.action));
}

}  // namespace cex::listen
