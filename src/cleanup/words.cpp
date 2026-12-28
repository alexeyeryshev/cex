#include "words.hpp"

#include <algorithm>
#include <ranges>

namespace cex::cleanup {
namespace {

using namespace std::string_view_literals;

bool is_dash(char32_t c) { return c == U'—' || c == U'–'; }
bool is_mark(char32_t c) { return !is_alnum(c); }

}  // namespace

bool closes(char32_t c) { return U"\"'”’)]}"sv.contains(c); }

bool is_cjk(char32_t c) {
    constexpr std::pair<char32_t, char32_t> kRanges[] = { { 0x3000, 0x303F }, { 0x3400, 0x4DBF }, { 0x4E00, 0x9FFF },  { 0xF900, 0xFAFF },
                                                          { 0xFF01, 0xFF60 }, { 0xFFE0, 0xFFEE }, { 0x20000, 0x323AF } };
    return c >= 0x3000 && std::ranges::any_of(kRanges, [c](const auto & r) { return c >= r.first && c <= r.second; });
}

std::string_view Atom::for_model() const { return { core.data(), core.size() + trim_end(gap, is_space).size() }; }

std::vector<Atom> split_atoms(std::string_view text) {
    const auto        at = [&](size_t i) { return next_char(text, i); };
    std::vector<Atom> atoms;
    for (size_t i = 0; i < text.size();) {
        const size_t start = i;
        size_t       end   = i;
        while (end < text.size() && !is_space(at(end))) next_char(text, end);
        const auto token = text.substr(start, end - start);
        // An address and a flag stay in one part. Other words end at a dash, and each Chinese character is one word.
        if (token.contains("://") || token.contains('@') || token.starts_with("--")) i = end;
        else if (!is_cjk(next_char(text, i)))
            while (i < end && !is_cjk(at(i)) && !is_dash(at(i)) && !text.substr(i).starts_with("--")) next_char(text, i);
        const size_t core_end = i;
        if (text.substr(i).starts_with("--")) i += 2;
        while (i < text.size() && (is_space(at(i)) || is_dash(at(i)))) next_char(text, i);
        atoms.push_back({ text.substr(start, core_end - start), text.substr(core_end, i - core_end) });
    }
    return atoms;
}

std::string bare(std::string_view word) { return replace_all(lower(trim_end(trim_start(word, is_mark), is_mark)), "’", "'"); }

bool ends_sentence(std::string_view word) {
    word = trim_end(word, closes);
    return word.ends_with('.') || word.ends_with('?') || word.ends_with('!');
}

bool keeps_marks(std::string_view word) {
    if (word.starts_with("--")) return true;
    bool small = false, number = false, in_part = false;
    int  parts = 0;  // The parts between dots that have a letter or a digit.
    for (size_t i = 0; i < word.size();) {
        const char32_t c = next_char(word, i);
        if (is_cjk(c) || U"@/\\_`-"sv.contains(c) || (small && c >= 'A' && c <= 'Z')) return true;
        small = c >= 'a' && c <= 'z';
        number |= kind_of(c) == CharKind::number;
        if (c == '.') in_part = false;
        else if (is_alnum(c) && !std::exchange(in_part, true)) ++parts;
    }
    return parts > 1 || (number && !std::ranges::all_of(bare(word), [](char c) { return is_digit(c); }));
}
bool keeps_case(std::string_view word) {
    if (keeps_marks(word)) return true;
    for (size_t i = 0; i < word.size();)
        if (kind_of(next_char(word, i)) == CharKind::number) return true;
    return false;
}

std::optional<size_t> find_word(std::string_view list, std::string_view word) {
    size_t i = 0;
    for (const auto item : std::views::split(list, ' ')) {
        if (std::string_view(item) == word) return i;
        ++i;
    }
    return {};
}

void keep_meaning(std::span<const Atom> atoms, std::span<Edit> edits) {
    const size_t n     = edits.size();
    const auto   word  = [&](size_t i) { return i < n ? bare(atoms[i].core) : std::string(); };
    const auto   pause = [&](size_t i) { return atoms[i].core.ends_with(',') || ends_sentence(atoms[i].core); };
    const auto   is_no = [](std::string_view w) { return find_word("no not never", w).has_value(); };

    for (size_t start = 0, end; start < n; start = end) {
        end = start + 1;
        if (edits[start] == Edit::keep) continue;
        while (end < n && edits[end] != Edit::keep) ++end;

        // "we can't, uh, we can't": the first `copy` words of the deletion come again after it, so nothing gets lost.
        size_t copy = end - start;
        for (; copy > 0; --copy) {
            const auto again = [&](size_t i) { return end + i < n && edits[end + i] == Edit::keep && !word(start + i).empty() && word(start + i) == word(end + i); };
            if (std::ranges::all_of(std::views::iota(0uz, copy), again) && std::ranges::all_of(edits.subspan(start + copy, end - start - copy), [](Edit e) { return e == Edit::filler; }) &&
                !(copy == 1 && is_no(word(start))))
                break;
        }
        // "One last round, one last round." and "Go, go, go!" repeat words to make them stronger.
        const auto stronger = [&] {
            if (end == n || !pause(end - 1) || std::ranges::any_of(edits.subspan(start, end - start), [](Edit e) { return e != Edit::restart; })) return false;
            if (copy == end - start && ends_sentence(atoms[end + copy - 1].core)) return true;
            return ends_sentence(atoms[end].core) && !word(end).empty() && std::ranges::all_of(std::views::iota(start, end), [&](size_t i) { return pause(i) && word(i) == word(end); });
        };
        // "She was like, wait": this "like" starts a quote.
        const auto quotes = [&](size_t i) {
            return i > 0 && i + 1 < n && edits[i] == Edit::filler && word(i) == "like" &&
                   find_word("am is are was were be been i'm he's she's it's we're they're you're say says said go goes went", word(i - 1)) &&
                   (atoms[i + 1].core.starts_with('"') || atoms[i + 1].core.starts_with("“") || atoms[i + 1].core.starts_with("‘") ||
                    find_word("i we you he she they it let's wait stop hey wow oh what why how", word(i + 1)));
        };
        const auto important = [&](size_t i) {
            const auto w = word(i);
            return edits[i] != Edit::correction && i >= start + copy &&
                   (keeps_case(atoms[i].core) || is_no(w) || w.ends_with("n't") || find_word("none nothing nobody cannot neither nor without", w));
        };
        if (stronger() || std::ranges::any_of(std::views::iota(start, end), [&](size_t i) { return quotes(i) || important(i); })) {
            std::ranges::fill(edits.subspan(start, end - start), Edit::keep);
            continue;
        }
        // "I know what I mean" needs its "I mean".
        for (size_t i = std::max(start, 1uz); i + 1 < end; ++i)
            if (edits[i] == Edit::filler && edits[i + 1] == Edit::filler && word(i) == "i" && word(i + 1) == "mean" && find_word("when whenever what whatever if", word(i - 1)) &&
                trim_end(atoms[i - 1].core, is_mark).size() == atoms[i - 1].core.size())
                edits[i] = edits[i + 1] = Edit::keep;
    }
    if (std::ranges::none_of(edits, [](Edit e) { return e == Edit::keep; })) std::ranges::fill(edits, Edit::keep);
}

}  // namespace cex::cleanup
