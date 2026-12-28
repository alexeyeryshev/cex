// Reads the words of a command. Each function removes what it finds, so the options can have any order. `mistake` then
// tells the first thing that is wrong.
//
//     Args       args(words);
//     const bool json  = args.flag("--json");
//     const auto limit = args.value("--limit", parse_number<size_t>, "a number");
//     const auto query = args.word();                              // After the options.
//     if (const auto why = args.mistake()) return wrong(*why);      // "unknown argument '--jsn' (try --help)"
#pragma once
#include "command.hpp"
#include "core.hpp"

#include <algorithm>

namespace cex {

class Args {
  public:
    explicit Args(CommandWords words) : all_(words), left_(words.begin(), words.end()) {}

    bool flag(std::string_view name) { return std::erase(left_, name) > 0; }
    // The word after an option. The last one counts if the option comes again.
    std::optional<std::string_view> value(std::string_view option) {
        std::optional<std::string_view> found;
        for (auto at = std::ranges::find(left_, option); at != left_.end(); at = std::ranges::find(left_, option)) {
            const bool last = at + 1 == left_.end();
            if (last) blame(std::format("flag {} requires an argument", option));
            else found = at[1];
            left_.erase(at, last ? left_.end() : at + 2);
        }
        return found;
    }
    // The same for a value that has rules. `expected` describes a good value for the user.
    template <class Parse> auto value(std::string_view option, Parse parse, std::string_view expected) {
        const auto text = value(option);
        auto       v    = text ? parse(*text) : decltype(parse(*text)){};
        if (text && !v) blame(std::format("invalid {} '{}' (expected {})", option, *text, expected));
        return v;
    }
    // The next word that is not an option.
    std::optional<std::string_view> word() {
        if (left_.empty() || left_.front().starts_with("--")) return {};
        const auto w = left_.front();
        left_.erase(left_.begin());
        return w;
    }
    // Removes the name of a command: the first word, or an option at each place if the first word is an option.
    bool name(std::string_view name) {
        if (left_.empty() || left_.front().starts_with("--")) return name.starts_with("--") && flag(name);
        return left_.front() == name && word();
    }
    std::vector<std::string_view> rest() { return std::exchange(left_, {}); }

    // True if the word was there, also if a function removed it.
    [[nodiscard]] bool given(std::string_view word) const { return std::ranges::contains(all_, word); }
    // The first mistake. A word that nobody wanted is also one.
    [[nodiscard]] std::optional<std::string> mistake() const {
        if (!mistake_.empty()) return mistake_;
        return left_.empty() ? std::nullopt : std::optional(std::format("unknown argument '{}' (try --help)", left_.front()));
    }

  private:
    void blame(std::string why) {
        if (mistake_.empty()) mistake_ = std::move(why);
    }
    CommandWords                  all_;
    std::vector<std::string_view> left_;
    std::string                   mistake_;
};

}  // namespace cex
