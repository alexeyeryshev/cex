// Writes spoken numbers, units, and addresses with digits and symbols: "forty two dollars" becomes "$42".
#pragma once
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace cex::cleanup {

// What the model finds in a text, in the order of its labels.
enum class Spoken : uint8_t { number, email, url, code, unit };

// The rules are strict: words that do not fit them have no written form, and they must stay as the user said them.
// Marks around the words stay: "(two hundred fifty dollars)," becomes "($250),".
std::optional<std::string> write_spoken(Spoken kind, std::span<const std::string_view> words);

// The last pass over the whole text, for mistakes of the speech models that need no clean-up model to find:
// clock times ("at 2.30", "at 1430"), e-mail addresses ("alex.smith at example dot com"), file names, and versions.
void finish_text(std::string & text, bool clock_times);

std::optional<uint64_t> small_number(std::string_view word);  // "zero" to "nineteen".
std::optional<uint64_t> tens(std::string_view word);          // "twenty" to "ninety".
bool                    is_amount(std::string_view word);     // A unit or a currency.

}  // namespace cex::cleanup
