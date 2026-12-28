#include "steps.hpp"
#include "unicode.hpp"

#include <array>

namespace cex::steps {
namespace {

constexpr size_t kNone = std::string_view::npos;

bool in_word(char32_t c) { return is_alnum(c) || c == '_'; }

// The end of `find` in the text at `i`. Two characters that are equal without case can have a different size.
size_t match(std::string_view t, size_t i, std::string_view find) {
    for (size_t k = 0; k < find.size();)
        if (i == t.size() || fold_case(next_char(t, i)) != fold_case(next_char(find, k))) return kNone;
    return i;
}
size_t match(std::string_view t, size_t i, const Rule & rule, char32_t before) {
    if (rule.whole_word && in_word(before)) return kNone;
    const size_t end  = match(t, i, rule.find);
    size_t       next = end;
    return end != kNone && end < t.size() && rule.whole_word && in_word(next_char(t, next)) ? kNone : end;
}

// "My email." and "my email" are the same command.
std::string_view without_end_marks(std::string_view s) {
    for (s = trim_spaces(s); !s.empty() && std::string_view(".!?,").contains(s.back());) s = trim_spaces(s.substr(0, s.size() - 1));
    return s;
}

// Changes a phrase between other words. All letters that are not ASCII belong to a word here.
void replace_phrase(std::string & t, std::string_view phrase, std::string_view with) {
    const auto  in_name = [](char c) { return is_alnum(c) || c == '_' || static_cast<unsigned char>(c) >= 0x80; };
    std::string out;
    size_t      done = 0;
    for (size_t i = 0; (i = find_ascii(t, phrase, i)) != kNone;) {
        const size_t end = i + phrase.size();
        if ((i > 0 && in_name(t[i - 1])) || (end < t.size() && in_name(t[end]))) {
            ++i;
            continue;
        }
        out.append(t, done, i - done) += with;
        done = i = end;
    }
    if (done > 0) t = out.append(t, done);
}

}  // namespace

std::vector<Rule> rules_of(std::span<const Replacement> replacements, std::span<const Term> terms) {
    std::vector<Rule> rules;
    for (const auto & r : replacements) rules.push_back({ r.find, r.with, r.whole_word });
    for (const auto & t : terms) rules.push_back({ t.term, t.term });
    for (const auto & t : terms)
        for (const auto & sound : t.sounds_like) rules.push_back({ sound, t.term });
    return rules;
}

bool contains(std::string_view t, const Rule & rule) {
    char32_t before = 0;
    for (size_t i = 0; i < t.size(); before = next_char(t, i))
        if (match(t, i, rule, before) != kNone) return true;
    return false;
}

bool replace(std::string & t, std::span<const Rule> rules) {
    if (rules.empty() || t.empty()) return false;
    // Rules with the same first letter form a chain. Most positions of the text then cost one look into the table.
    std::array<uint32_t, 256> first{};  // The number of a rule, from 1.
    std::vector<uint32_t>     next(rules.size());
    const auto                slot = [&](char32_t c) -> uint32_t & { return first[fold_case(c) % first.size()]; };
    for (size_t r = rules.size(); r-- > 0;) {
        size_t i = 0;
        if (!rules[r].find.empty()) next[r] = std::exchange(slot(next_char(rules[r].find, i)), static_cast<uint32_t>(r + 1));
    }

    std::string out;
    size_t      done   = 0;
    char32_t    before = 0;
    for (size_t i = 0; i < t.size();) {
        size_t         after = i, longest = i;
        const char32_t c     = next_char(t, after);
        const Rule *   best  = nullptr;
        for (uint32_t r = slot(c); r; r = next[r - 1])
            if (const size_t end = match(t, i, rules[r - 1], before); end != kNone && end > longest) longest = end, best = &rules[r - 1];
        if (best) {
            out.append(t, done, i - done) += best->with;
            done = after = longest;
        }
        before = best ? char_before(t, after) : c;
        i      = after;
    }
    if (done == 0) return false;
    t = out.append(t, done);
    return true;
}

bool is_command(std::string_view t, std::string_view command) { return equal_folded(without_end_marks(t), without_end_marks(command)); }

bool expand_snippets(std::string & t, std::span<const Snippet> snippets) {
    for (const auto & s : snippets)
        if (!s.trigger.empty() && is_command(t, s.trigger)) return t = s.text, true;
    for (const auto & s : snippets)
        if (!s.trigger.empty()) replace_phrase(t, s.trigger, s.text);
    return false;
}

void run_text_commands(std::string & t, std::span<const TextCommand> commands) {
    for (const auto & c : commands)
        if (const auto trigger = trim_spaces(c.trigger); c.enabled && !trigger.empty() && equal_folded(trim_spaces(t), trigger)) return void(t = c.text);
}

}  // namespace cex::steps
