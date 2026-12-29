#include "../models/catalog.hpp"
#include "cleanup.hpp"
#include "numbers.hpp"
#include "words.hpp"

namespace cex {
namespace {

using namespace cleanup;

bool is_number(std::string_view word) {
    const bool digits = word.find_first_of("0123456789") != word.npos && word.find_first_not_of("0123456789.,") == word.npos;
    return digits || small_number(word) || tens(word) || find_word("hundred thousand million billion", word);
}
// "Twenty-one point five."
bool has_only_numbers(std::string_view text) {
    const auto parts = replace_all(text, "-", " ");
    bool       found = false;
    for (const auto part : split_words(parts)) {
        const auto word = bare(part);
        if (is_number(word)) found = true;
        else if (!word.empty() && !find_word("and point minus negative", word)) return false;
    }
    return found;
}

}  // namespace

bool wants_cleanup(const Settings & settings, const Mode & mode, std::string_view model_file, std::string_view heard, std::string_view text) {
    if (!settings.cleanup_enabled || !mode.clean || mode.style == Style::verbatim || trim(text).empty() || has_only_numbers(text)) return false;
    if (only_english(model_file)) return true;
    const std::string      asked    = speech_language(model_file, mode.language.empty() ? settings.model_lang : mode.language);
    const std::string_view language = asked.empty() ? heard : asked;
    return language.empty() ? is_english(text) : starts_ascii(language, "en");  // Also "en-US".
}

}  // namespace cex
