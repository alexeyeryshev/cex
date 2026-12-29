// The text rules of the user: words, replacements, snippets, spoken commands, and modes for apps and websites.
#pragma once
#include "../base/fields.hpp"

namespace cex {

struct Replacement {
    std::string find, with;
    bool        whole_word = true;
    bool        operator==(const Replacement &) const = default;
};
struct Snippet {
    std::string trigger, text;
    bool        operator==(const Snippet &) const = default;
};
struct Term {
    std::string              term;
    std::vector<std::string> sounds_like;
    bool                     operator==(const Term &) const = default;
};
// The whole transcript is the trigger, and the text replaces it.
struct TextCommand {
    std::string id, trigger, text;
    bool        enabled = true;
    bool        operator==(const TextCommand &) const = default;
};

enum class Style : uint8_t { verbatim, polished, casual, notes };
template <> inline constexpr auto kNames<Style> =
    names<Style>({ { Style::verbatim, "verbatim" }, { Style::polished, "polished" }, { Style::casual, "casual" }, { Style::notes, "notes" } });

// Settings for a group of apps and websites. The global mode is for all others.
struct Mode {
    std::string              id, name;
    bool                     global = false;
    std::vector<std::string> apps, hosts;
    Style                    style = Style::polished;
    bool                     cjk_spacing = true, clean = true, send = false;
    std::string              model, language;  // Empty: those of the app. No dictation uses this model yet, as in Hex 4.
    std::vector<Replacement> replacements;
    std::string              transform;  // The name of a script in the `transforms` folder.
    bool                     operator==(const Mode &) const = default;
};

template <> inline constexpr auto kFields<Replacement> =
    std::tuple{ Field{ "find", &Replacement::find }, Field{ "with", &Replacement::with }, Field{ "whole_word", &Replacement::whole_word } };
template <> inline constexpr auto kFields<Snippet>     = std::tuple{ Field{ "trigger", &Snippet::trigger }, Field{ "text", &Snippet::text } };
template <> inline constexpr auto kFields<Term>        = std::tuple{ Field{ "term", &Term::term }, Field{ "sounds_like", &Term::sounds_like } };
template <> inline constexpr auto kFields<TextCommand> = std::tuple{ Field{ "id", &TextCommand::id }, Field{ "trigger", &TextCommand::trigger },
                                                                     Field{ "text", &TextCommand::text }, Field{ "enabled", &TextCommand::enabled } };
template <> inline constexpr auto kFields<Mode> =
    std::tuple{ Field{ "id", &Mode::id },       Field{ "name", &Mode::name },   Field{ "global", &Mode::global }, Field{ "apps", &Mode::apps },         Field{ "hosts", &Mode::hosts },
                Field{ "style", &Mode::style }, Field{ "cjk_spacing", &Mode::cjk_spacing }, Field{ "clean", &Mode::clean },   Field{ "send", &Mode::send },
                Field{ "model", &Mode::model }, Field{ "language", &Mode::language }, Field{ "replacements", &Mode::replacements }, Field{ "transform", &Mode::transform } };

// The rules as text, for the command line and for import: `from=>to; ~part=>other`. A `~` also changes parts of words.
// A backslash protects `;`, `\`, and the letters n and r (new line).
std::vector<Replacement> parse_replacements(std::string_view text);
std::string              print_rules(const std::vector<Replacement> & rules);
std::vector<Snippet>     parse_snippets(std::string_view text);
std::string              print_rules(const std::vector<Snippet> & rules);

}  // namespace cex
