#include "steps.hpp"
#include "unicode.hpp"

#include <algorithm>
#include <array>
#include <ranges>

namespace cex::steps {
namespace {

using namespace std::string_view_literals;

constexpr std::array kFillers{ "um"sv, "umm"sv, "uh"sv, "uhh"sv, "uhm"sv, "er"sv, "erm"sv, "ah"sv, "ahh"sv, "hmm"sv, "hmmm"sv, "mm"sv, "mhm"sv };
// A period after these words, or after one letter, is not the end of the sentence.
constexpr std::array kAbbreviations{ "e.g"sv, "i.e"sv, "etc"sv, "vs"sv, "dr"sv, "mr"sv, "mrs"sv, "ms"sv, "prof"sv, "jr"sv, "sr"sv, "st"sv, "inc"sv, "ltd"sv, "corp"sv, "no"sv };
constexpr std::array kTechWords{
    "GitHub"sv,     "GitLab"sv,   "macOS"sv,  "iOS"sv,   "iPadOS"sv, "iPhone"sv, "iPad"sv,    "AirPods"sv, "Xcode"sv, "TypeScript"sv, "JavaScript"sv, "GraphQL"sv,
    "PostgreSQL"sv, "Postgres"sv, "SQLite"sv, "MySQL"sv, "OpenAI"sv, "OAuth"sv,  "JSON"sv,    "YAML"sv,    "TOML"sv,  "OpenCode"sv,   "Kubernetes"sv, "Cloudflare"sv,
    "Tailscale"sv,  "API"sv,      "APIs"sv,   "SDK"sv,   "CLI"sv,    "SQL"sv,    "URL"sv,     "URLs"sv,    "HTML"sv,  "CSS"sv,        "CPU"sv,        "GPU"sv,
    "WASM"sv,       "WebRTC"sv,   "WebGPU"sv, "WebGL"sv, "gRPC"sv,   "LLVM"sv,   "PyTorch"sv, "CoreML"sv,
};
constexpr std::pair<std::string_view, std::string_view> kTechNames[] = { { "nextjs", "Next.js" }, { "nodejs", "Node.js" }, { "vscode", "VS Code" } };

std::string_view tech_word(std::string_view word) {
    for (const auto w : kTechWords)
        if (equal_ascii(w, word)) return w;
    for (const auto & [spoken, written] : kTechNames)
        if (equal_ascii(spoken, word)) return written;
    return word;
}

// Adds the line without its fillers to `out`.
void add_without_fillers(std::string & out, std::string_view line) {
    const size_t start = out.size();
    const auto   words = trim_spaces(line);
    if (words.empty()) return void(out += line);
    if (line.starts_with(' ')) out += ' ';
    const size_t first   = out.size();
    bool         capital = false;  // The next word starts a sentence.
    for (std::string_view word : split_words(words)) {
        const size_t from   = std::min(word.find_first_not_of(",-"), word.size());
        const size_t to     = std::max(word.find_last_not_of(",.!?;:") + 1, from);
        const auto   core   = word.substr(from, to - from), marks = word.substr(to);
        const bool   empty  = out.size() == first;
        if (one_of(core, kFillers)) {
            if (empty) capital |= core[0] < 'a';
            else if (marks == "." || marks == "!" || marks == "?") {
                // The mark now ends the word before the filler.
                if (out.back() == ',') out.pop_back();
                if (!".!?"sv.contains(out.back())) out += marks;
                capital = true;
            }
            continue;
        }
        if (empty) word.remove_prefix(std::min(word.find_first_not_of(','), word.size()));
        const bool change = std::exchange(capital, false);
        if (word.empty()) continue;
        if (!empty) out += ' ';
        out += word;
        if (change) out[out.size() - word.size()] = upper_ascii(word[0]);
    }
    if (out.size() == first) return out.resize(start);
    if (out.ends_with(',') && !out.ends_with(" ,") && !words.ends_with(',')) out.pop_back();
}

bool is_cjk(char32_t c) {
    constexpr std::pair<char32_t, char32_t> kRanges[] = { { 0x1100, 0x11FF }, { 0x3040, 0x30FF }, { 0x3130, 0x318F }, { 0x31F0, 0x31FF }, { 0x3400, 0x4DBF },  { 0x4E00, 0x9FFF },
                                                          { 0xA960, 0xA97F }, { 0xAC00, 0xD7FF }, { 0xF900, 0xFAFF }, { 0xFF66, 0xFF9D }, { 0x20000, 0x323AF } };
    return c >= 0x1100 && std::ranges::any_of(kRanges, [c](const auto & r) { return c >= r.first && c <= r.second; });
}
bool starts_url(std::string_view t, size_t i) {
    if (i > 0 && is_alnum(t[i - 1])) return false;
    return std::ranges::any_of(std::array{ "https://"sv, "http://"sv, "ftp://"sv, "www."sv }, [&](auto scheme) { return starts_ascii(t.substr(i), scheme); });
}
// Puts a space between Chinese, Japanese, or Korean text and a Latin word or a number. A URL stays in one part.
void space_cjk(std::string & t) {
    if (std::ranges::none_of(t, [](char c) { return static_cast<unsigned char>(c) >= 0x80; })) return;
    enum class Kind : uint8_t { other, latin, cjk } before = Kind::other;
    std::string out;
    out.reserve(t.size() + t.size() / 8);
    for (size_t i = 0; i < t.size();) {
        const size_t start = i;
        Kind         kind  = Kind::latin;
        if (starts_url(t, i)) {
            while (i < t.size() && !is_space(t[i])) ++i;
        } else if (const char32_t c = next_char(t, i); c >= 0x80 || !is_alnum(static_cast<char>(c))) {
            kind = is_cjk(c) ? Kind::cjk : Kind::other;
        }
        if (before != kind && before != Kind::other && kind != Kind::other) out += ' ';
        out.append(t, start, i - start);
        before = kind;
    }
    t.swap(out);
}

// The end of a separator between two items of a list, or `i`.
size_t skip_separator(std::string_view t, size_t i) {
    if (t[i] == '\n' || t[i] == '\r' || (t[i] == ';' && i + 1 < t.size() && (t[i + 1] == ' ' || t[i + 1] == '\t'))) return i + 1;
    if (i > 0 && !is_space(t[i - 1])) return i;
    for (const auto marker : { "next point"sv, "bullet point"sv, "next bullet"sv, "bullet"sv }) {
        const size_t end = i + marker.size();
        if (starts_ascii(t.substr(i), marker) && (end == t.size() || !is_alnum(t[end]))) return std::min(t.find_first_not_of(":,- \t", end), t.size());
    }
    return i;
}
void make_list(std::string & t) {
    std::string out;
    size_t      start = 0;
    bool        list  = false;
    const auto  add   = [&](size_t end) {
        if (const auto item = trim_spaces(std::string_view(t).substr(start, end - start)); !item.empty()) (out += out.empty() ? "- " : "\n- ") += item;
    };
    for (size_t i = 0; i < t.size();) {
        const size_t next = skip_separator(t, i);
        if (next == i) {
            ++i;
            continue;
        }
        add(i);
        start = i = next;
        list      = true;
    }
    if (!list) return;
    add(t.size());
    t.swap(out);
}

}  // namespace

void remove_fillers(std::string & t) {
    std::string out;
    out.reserve(t.size());
    for (const auto line : std::views::split(t, '\n')) {
        if (line.begin() != t.begin()) out += '\n';
        add_without_fillers(out, std::string_view(line));
    }
    t.swap(out);
}

void write_tech_words(std::string & t) {
    const auto ends_word = [&](size_t i) { return i >= t.size() || " \t\n\r,;:!?()[]\"'"sv.contains(t[i]); };
    for (size_t i = 0; i < t.size();) {
        const size_t start = i;
        while (i < t.size() && is_alnum(t[i])) ++i;
        if (i == start) {
            ++i;
            continue;
        }
        if ((start > 0 && !ends_word(start - 1)) || !(ends_word(i) || (t[i] == '.' && ends_word(i + 1)))) continue;
        const auto word    = std::string_view(t).substr(start, i - start);
        const auto written = tech_word(word);
        if (written == word) continue;
        t.replace(start, word.size(), written);
        i = start + written.size();
    }
}

void drop_period(std::string & t) {
    const auto text = trim_spaces(t);
    if (!text.ends_with('.') || text.contains('\n')) return;
    const auto sentence = text.substr(0, text.size() - 1);
    const auto word     = sentence.substr(sentence.find_last_of(" \t") + 1);
    for (size_t i = 0; i + 1 < sentence.size(); ++i)
        if (".!?"sv.contains(sentence[i]) && (sentence[i + 1] == ' ' || sentence[i + 1] == '\t')) return;
    if (sentence.empty() || sentence.ends_with('.') || word.size() == 1 || one_of(word, kAbbreviations)) return;
    t.resize(static_cast<size_t>(sentence.data() + sentence.size() - t.data()));
}

void drop_chat_period(std::string & t) {
    if (t.size() < 2 || t.back() != '.') return;
    const auto sentence = std::string_view(t).substr(0, t.size() - 1);
    if (sentence.find_first_of("\n\r.?!") == sentence.npos && count_words(sentence) <= 12) t.pop_back();
}

void sign(std::string & t, std::string_view signature, bool same_line) {
    std::string line(cut(signature, 200));
    for (char & c : line)
        if (static_cast<unsigned char>(c) < ' ' || c == 0x7F) c = ' ';
    trim_ends(line);
    if (line.empty() || trim_spaces(t).empty() || trim_spaces(t).ends_with(line)) return;
    (t += same_line ? ' ' : '\n') += line;
}

void apply_style(std::string & t, Style style, bool cjk_spacing) {
    trim_ends(t);
    if (style == Style::verbatim) return;
    if (cjk_spacing) space_cjk(t);
    if (style == Style::casual) drop_chat_period(t), uncapitalize(t);
    if (style == Style::notes) make_list(t);
}

}  // namespace cex::steps
