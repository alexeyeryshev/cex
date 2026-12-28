#include "steps.hpp"
#include "unicode.hpp"

namespace cex::steps {
namespace {

using namespace std::string_view_literals;

constexpr size_t kNone = std::string_view::npos;

enum class Command : uint8_t { paragraph, line, open_quote, close_quote };
struct Phrase {
    std::string_view words;
    Command          command;
};
constexpr Phrase kPhrases[] = {
    { "new paragraph", Command::paragraph },     { "new line", Command::line },
    { "line break", Command::line },             { "open quote", Command::open_quote },
    { "close quote", Command::close_quote },     { "nuevo parrafo", Command::paragraph },
    { "nueva linea", Command::line },            { "salto de linea", Command::line },
    { "abrir comillas", Command::open_quote },   { "abre comillas", Command::open_quote },
    { "cerrar comillas", Command::close_quote }, { "cierra comillas", Command::close_quote },
};

// The words next to a symbol that lose their space.
enum class Joins : uint8_t { next, both, previous };
struct Symbol {
    std::string_view words;
    char             symbol;
    Joins            joins;
};
constexpr Symbol kSymbols[] = {
    { "hashtag", '#', Joins::next },       { "hash sign", '#', Joins::next },  { "at sign", '@', Joins::next },      { "underscore", '_', Joins::both },
    { "hyphen", '-', Joins::both },        { "slash", '/', Joins::both },      { "comma", ',', Joins::previous },    { "semicolon", ';', Joins::previous },
    { "colon", ':', Joins::previous },     { "arroba", '@', Joins::next },     { "guion bajo", '_', Joins::both },   { "guion", '-', Joins::both },
    { "punto y coma", ';', Joins::previous }, { "coma", ',', Joins::previous }, { "dos puntos", ':', Joins::previous },
};

bool is_blank(char32_t c) { return c == ' ' || c == '\t' || c == 0xA0; }
bool joins_words(char32_t c) { return c == '-' || c == '\'' || c == U'’'; }
bool in_word(char32_t c) { return is_alnum(c) || joins_words(c); }

size_t skip(std::string_view t, size_t i, std::u32string_view marks = {}) {
    for (size_t next = i; i < t.size(); i = next)
        if (const char32_t c = next_char(t, next); !is_blank(c) && !marks.contains(c)) break;
    return i;
}
void trim_end(std::string & out, std::u32string_view marks = {}, size_t from = 0) {
    for (size_t i = out.size(); i > from; out.resize(i))
        if (const char32_t c = previous_char(out, i); !is_blank(c) && !marks.contains(c)) break;
}

// A small letter without its Spanish accent.
char plain(char32_t c) {
    if (c < 0x80) return lower_ascii(static_cast<char>(c));
    const size_t at = U"áéíóúüÁÉÍÓÚÜ"sv.find(c);
    return at == U""sv.npos ? '\0' : "aeiouuaeiouu"[at];
}

// The end of the words at `i`, or none. They must be whole words in one line.
size_t match(std::string_view t, size_t i, std::string_view words, bool (*continues)(char32_t) = in_word) {
    for (const char c : words) {
        const size_t start = i;
        if (c == ' ') {
            if ((i = skip(t, i)) == start) return kNone;
        } else if (i == t.size() || plain(next_char(t, i)) != c) {
            return kNone;
        }
    }
    size_t next = i;
    return i < t.size() && continues(next_char(t, next)) ? kNone : i;
}

struct Span {
    size_t begin, end;
};
size_t match_unquote(std::string_view t, size_t i) {
    const size_t end = match(t, i, "unquote");
    return end == kNone ? match(t, i, "end quote") : end;
}
// The "unquote" for the text after "quote": it follows 1 to 12 words of one sentence.
std::optional<Span> find_unquote(std::string_view t, size_t start) {
    const auto after_the = [&](size_t i) {
        const auto before = trim(t.substr(start, i - start));
        return equal_ascii(before.substr(before.find_last_of(" \t") + 1), "the");
    };
    int words = 0;
    for (size_t i = start; i < t.size();) {
        if (t[i] == '\n' || t[i] == '\r') return {};
        if (".?!"sv.contains(t[i])) {
            const size_t begin = skip(t, i + 1), end = match_unquote(t, begin);
            return words > 0 && end != kNone ? std::optional(Span{ begin, end }) : std::nullopt;
        }
        size_t next = i;
        if (!is_alnum(next_char(t, next))) {
            i = next;
            continue;
        }
        if (match(t, i, "end") != kNone && after_the(i)) return {};  // "Before the end quote …"
        if (const size_t end = match_unquote(t, i); end != kNone) return words > 0 ? std::optional(Span{ i, end }) : std::nullopt;
        if (words++ == 12 || match(t, i, "quote") != kNone) return {};
        while (i = next, next < t.size() && in_word(next_char(t, next))) {}
    }
    return {};
}

// Writes the result of a command, and returns the place where the text continues.
size_t write(std::string & out, Command command, std::string_view t, size_t end) {
    switch (command) {
        case Command::paragraph:
        case Command::line:
            trim_end(out, U",;");
            out += command == Command::line ? "\n" : "\n\n";
            return skip(t, end, U",.;:");
        case Command::open_quote: {
            const bool space = !out.empty();
            trim_end(out);
            if (space && (out.empty() || !"\n([\""sv.contains(out.back()))) out += ' ';
            out += '"';
            return skip(t, end, U",.:");
        }
        case Command::close_quote:
            trim_end(out, U",");
            out += '"';
            end         = skip(t, end);
            size_t next = end;
            if (end < t.size() && is_alnum(next_char(t, next))) out += ' ';
            return end;
    }
    std::unreachable();
}

void run(std::string & t, std::span<const Phrase> phrases) {
    std::string         out;
    size_t              done = 0;
    std::optional<Span> unquote;  // The end of the quotation that is open.
    char32_t            before = 0;
    for (size_t i = 0; i < t.size();) {
        size_t  end     = kNone;
        Command command = Command::close_quote;
        if (unquote && unquote->begin == i) {
            end = unquote->end;
        } else if (!in_word(before)) {
            for (const auto & p : phrases)
                if (end == kNone && (end = match(t, i, p.words)) != kNone) command = p.command;
            if (end == kNone && !unquote && (end = match(t, i, "quote")) != kNone) {
                command = Command::open_quote;
                if (!(unquote = find_unquote(t, end))) end = kNone;
            }
        }
        if (end == kNone) {
            before = next_char(t, i);
            continue;
        }
        out.append(t, done, i - done);
        if (unquote && unquote->begin == i) {
            // "Ready? Unquote." has two marks, and the first one is enough.
            const auto quoted = trim(out);
            if (end < t.size() && ".?!"sv.contains(t[end]) && !quoted.empty() && ".?!"sv.contains(quoted.back())) ++end;
            unquote.reset();
        }
        done = i = write(out, command, t, end);
        before   = char_before(t, i);
    }
    if (done > 0) t = out.append(t, done);
}

}  // namespace

void apply_commands(std::string & t) { run(t, kPhrases); }
void apply_quotes(std::string & t) { run(t, {}); }

void apply_symbols(std::string & t) {
    std::string out;
    size_t      done = 0, floor = 0;  // `floor` protects the last symbol: "a comma comma b" becomes "a,, b".
    char32_t    before = 0;
    for (size_t i = 0; i < t.size();) {
        size_t         end   = kNone;
        const Symbol * found = nullptr;
        for (const auto & s : kSymbols)
            if (!found && !is_alnum(before) && (end = match(t, i, s.words, is_alnum)) != kNone) found = &s;
        if (!found) {
            before = next_char(t, i);
            continue;
        }
        out.append(t, done, i - done);
        if (found->joins != Joins::next) trim_end(out, U",", floor);
        out += found->symbol;
        floor = out.size();
        done = i = skip(t, end, U",.");
        if (found->joins == Joins::previous && i < t.size() && !"\n,.;:!?)]\""sv.contains(t[i])) out += ' ';
        before = char_before(t, i);
    }
    if (done > 0) t = out.append(t, done);
}

}  // namespace cex::steps
