// Voice control: what a spoken phrase means on the surface that has the focus.
//
//     Lexicon().plan(Mode::board, "Right twice, then down.")   // right, right, down
//     Lexicon().plan(Mode::board, "Right now")                 // Nothing.
//
// A phrase is a command only if all of its words are. The app never runs a part of a sentence.
#pragma once
#include "../base/core.hpp"

#include <string>
#include <vector>

namespace cex::listen {

// The surface that gets the words. `captions` is plain text and never a command.
enum class Mode : uint8_t { standby, board, dictation, opencode, captions };

enum class Action : uint8_t { ignore, mode, motion, up, down, left, right, next, previous, scroll_up, scroll_down, dictate, submit, ask };

struct Intent {
    Action action = Action::ignore;
    Mode   mode   = Mode::standby;  // For `Action::mode`: the new surface.
    size_t motion = 0;              // For `Action::motion`: the index in the lexicon.

    constexpr Intent() = default;
    constexpr Intent(Action a) : action(a) {}
    constexpr Intent(Mode m) : action(Action::mode), mode(m) {}
    static constexpr Intent move(size_t index) {
        Intent i(Action::motion);
        i.motion = index;
        return i;
    }
    constexpr bool operator==(const Intent &) const = default;
    constexpr explicit operator bool() const { return action != Action::ignore; }
    // The user can say "twice" after these.
    [[nodiscard]] constexpr bool repeatable() const { return action >= Action::motion && action <= Action::previous; }
};

// Lowercase, and without the punctuation at the end.
std::string phrase_key(std::string_view text);
Intent      intent_of(Mode mode, std::string_view text);

// What the focused app teaches: names for moves on the board, and difficult words. It cannot add another kind of command.
struct Lexicon {
    struct Motion {
        std::string              id;  // "game.hop"
        std::vector<std::string> say;
    };
    std::vector<Motion>      motions;
    std::vector<std::string> hints;

    // The rules are strict, because the text comes from another program. No value if one rule is broken.
    static std::optional<Lexicon> parse(std::string_view json);
    [[nodiscard]] bool            valid() const;

    // The commands of a sentence in order, at most 12. After a command, the next recording can continue the sentence ("then left").
    [[nodiscard]] std::vector<Intent> plan(Mode mode, std::string_view text, bool continuation = false) const;
    [[nodiscard]] std::string         name_of(Intent intent) const;

  private:
    [[nodiscard]] Intent command(Mode mode, std::string_view phrase) const;
};

}  // namespace cex::listen

namespace cex {
template <> inline constexpr auto kNames<listen::Mode> = names<listen::Mode>({
    { listen::Mode::standby, "standby" }, { listen::Mode::board, "board" }, { listen::Mode::dictation, "dictation" },
    { listen::Mode::opencode, "opencode" }, { listen::Mode::captions, "captions" },
});
template <> inline constexpr auto kNames<listen::Action> = names<listen::Action>({
    { listen::Action::ignore, "ignore" }, { listen::Action::mode, "mode" }, { listen::Action::motion, "sequence" }, { listen::Action::up, "up" },
    { listen::Action::down, "down" }, { listen::Action::left, "left" }, { listen::Action::right, "right" }, { listen::Action::next, "next" },
    { listen::Action::previous, "previous" }, { listen::Action::scroll_up, "scroll_up" }, { listen::Action::scroll_down, "scroll_down" },
    { listen::Action::dictate, "dictate" }, { listen::Action::submit, "submit" }, { listen::Action::ask, "ask" },
});
}  // namespace cex
