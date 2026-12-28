#include "rules.hpp"

namespace cex {
namespace {

std::string protect(std::string_view s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        const char c = s[i];
        if (c == '\n') out += "\\n";
        else if (c == '\r') out += "\\r";
        else if (c == ';') out += "\\;";
        // A backslash that starts no known pair stays as it is: `¯\_(ツ)_/¯`.
        else if (c == '\\' && (i + 1 == s.size() || std::string_view("\\;nr\n\r").contains(s[i + 1]))) out += "\\\\";
        else out += c;
    }
    return std::string(trim(out));
}
std::string plain(std::string_view s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        const char next = i + 1 < s.size() ? s[i + 1] : '\0';
        if (s[i] != '\\' || !next || !std::string_view("\\;nr").contains(next)) {
            out += s[i];
            continue;
        }
        out += next == 'n' ? '\n' : next == 'r' ? '\r' : next;
        ++i;
    }
    return out;
}

// Calls `f(left, right)` for each `left=>right`. A `;` or a new line ends a pair.
template <class F> void for_each_pair(std::string_view text, F && f) {
    for (size_t start = 0, i = 0; i <= text.size(); ++i) {
        if (i < text.size() && text[i] != ';' && text[i] != '\n') {
            if (text[i] == '\\' && i + 1 < text.size() && (text[i + 1] == ';' || text[i + 1] == '\\')) ++i;
            continue;
        }
        const auto   pair  = text.substr(start, i - start);
        const size_t arrow = pair.find("=>");
        start = i + 1;
        if (arrow == pair.npos) continue;
        const auto left = trim(pair.substr(0, arrow));
        if (!left.empty()) f(plain(left), plain(trim(pair.substr(arrow + 2))));
    }
}

}  // namespace

std::vector<Replacement> parse_replacements(std::string_view text) {
    std::vector<Replacement> out;
    for_each_pair(text, [&](std::string left, std::string right) {
        const bool part = left.size() > 1 && left[0] == '~';
        if (part) left = trim(std::string_view(left).substr(1));
        if (!left.empty()) out.push_back({ std::move(left), std::move(right), !part });
    });
    return out;
}
std::vector<Snippet> parse_snippets(std::string_view text) {
    std::vector<Snippet> out;
    for_each_pair(text, [&](std::string left, std::string right) {
        if (!right.empty()) out.push_back({ std::move(left), std::move(right) });
    });
    return out;
}
std::string print_rules(const std::vector<Replacement> & rules) {
    std::string out;
    for (const auto & r : rules)
        if (const auto find = protect(r.find); !find.empty()) out += std::format("{}{}{}=>{}", out.empty() ? "" : "\n", r.whole_word ? "" : "~", find, protect(r.with));
    return out;
}
std::string print_rules(const std::vector<Snippet> & rules) {
    std::string out;
    for (const auto & r : rules) {
        const auto trigger = protect(r.trigger), text = protect(r.text);
        if (!trigger.empty() && !text.empty()) out += std::format("{}{}=>{}", out.empty() ? "" : "\n", trigger, text);
    }
    return out;
}

}  // namespace cex
