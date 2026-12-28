// The steps of the text pipeline. Each step changes the text in place, so a step that finds nothing to do costs no memory.
// `finish_transcript` in pipeline.cpp has the order of the steps. A space at the start of a text is important: it separates
// the text from the words before it.
#pragma once
#include "../base/core.hpp"
#include "../store/rules.hpp"

#include <span>

namespace cex::steps {

// --- Sentences (sentences.cpp) ---

void trim_ends(std::string & t);
void collapse_spaces(std::string & t);  // One space between two words, and no space next to a line break.
void capitalize(std::string & t);       // The first word, if it is prose: "iOS", "src/main", and "x" stay.
void uncapitalize(std::string & t);     // The first word, but not "I", "I'm", "API", or "OpenCode".
void fix_sentences(std::string & t);    // Starts each sentence with a capital, and changes "the the" to "the".
// Connects the text to the last dictation, or to the text before the caret.
void continue_dictation(std::string & t, std::string_view last);
void continue_at_caret(std::string & t, std::string_view before);

// --- Rules of the user (rules.cpp) ---

struct Rule {
    std::string_view find, with;
    bool             whole_word = true;
};
std::vector<Rule> rules_of(std::span<const Replacement> replacements, std::span<const Term> terms = {});
bool              contains(std::string_view t, const Rule & rule);
// Changes the leftmost and longest matches. Case does not matter, the first of two equal rules wins, and no rule reads
// the text of another rule. Returns true after a change.
bool replace(std::string & t, std::span<const Rule> rules);
// Returns true if the whole text is a trigger. No other rule changes the text of that snippet.
bool expand_snippets(std::string & t, std::span<const Snippet> snippets);
void run_text_commands(std::string & t, std::span<const TextCommand> commands);  // A command replaces the whole text.

// --- Spoken commands in English and Spanish (spoken.cpp) ---

// The whole text is this command. Punctuation at the end does not matter.
bool is_command(std::string_view t, std::string_view command);
void apply_commands(std::string & t);  // "new line", "new paragraph", "open quote", "quote … unquote".
void apply_quotes(std::string & t);    // Only "quote … unquote".
void apply_symbols(std::string & t);   // "my underscore variable" becomes "my_variable".

// --- Style (style.cpp) ---

void remove_fillers(std::string & t);     // "Um, yes" becomes "Yes".
void write_tech_words(std::string & t);   // "github" becomes "GitHub".
void drop_period(std::string & t);        // At the end of one sentence.
void drop_chat_period(std::string & t);   // At the end of one short sentence.
void sign(std::string & t, std::string_view signature, bool same_line);
void apply_style(std::string & t, Style style, bool cjk_spacing);

}  // namespace cex::steps
