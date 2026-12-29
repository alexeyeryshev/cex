#include "typescript.hpp"

#include "../base/json.hpp"

#include <algorithm>

namespace cex {
namespace {

template <class... S> constexpr bool one_of(std::string_view s, S... options) { return ((s == options) || ...); }

// --- Tokens -------------------------------------------------------------------------------------------------

enum class Kind : uint8_t { word, text, number, regex, mark, template_open, template_middle, template_close, end };
struct Token {
    Kind   kind     = Kind::end;
    bool   new_line = false;  // The first token of its line.
    size_t begin = 0, end = 0;
    size_t pair = 0;  // Only an opening bracket: the token of the closing bracket.
};

constexpr bool in_name(char c) { return is_alnum(c) || c == '_' || c == '$' || c == '#' || c == '\\' || (c & 0x80); }

// `>` is always one mark, because `>>` can also end two lists of types.
constexpr std::string_view kMarks[] = { "...", "===", "!==", "**=", "<<=", "&&=", "||=", "?\?=", "=>", "==", "!=", "<=", "&&", "||", "??", "?.",
                                        "++",  "--",  "+=",  "-=",  "*=",  "/=",  "%=",  "&=",   "|=", "^=", "<<", "**" };

// Splits a file into tokens. It accepts damaged code; JavaScriptCore reports those errors later.
class Scanner {
  public:
    explicit Scanner(std::string_view source) : s_(source) {}

    std::vector<Token> run() {
        std::vector<size_t> open;
        for (;;) {
            Token t{ .new_line = space(), .begin = at_ };
            if (at_ < s_.size()) t.kind = scan(!open.empty() && tokens_[open.back()].kind == Kind::template_open);
            t.end = at_ = std::min(at_, s_.size());
            if (t.kind == Kind::template_open || one_of(text_of(t), "(", "[", "{")) {
                open.push_back(tokens_.size());
            } else if (!open.empty() && (t.kind == Kind::template_close || text_of(t) == closing(tokens_[open.back()]))) {
                tokens_[open.back()].pair = tokens_.size();
                open.pop_back();
            }
            if (t.kind == Kind::end)
                for (const size_t i : open) tokens_[i].pair = tokens_.size();
            tokens_.push_back(t);
            if (t.kind == Kind::end) return std::move(tokens_);
        }
    }

  private:
    [[nodiscard]] char             peek(size_t ahead = 0) const { return at_ + ahead < s_.size() ? s_[at_ + ahead] : '\0'; }
    [[nodiscard]] std::string_view text_of(const Token & t) const { return s_.substr(t.begin, t.end - t.begin); }
    [[nodiscard]] std::string_view closing(const Token & open) const { return s_[open.begin] == '(' ? ")" : s_[open.begin] == '[' ? "]" : "}"; }

    // Moves past white space and comments. Returns true at the start of a line.
    bool space() {
        const size_t start = at_;
        for (; at_ < s_.size(); ++at_) {
            const auto rest = s_.substr(at_);
            if (rest.starts_with("//")) at_ = std::min(s_.find('\n', at_), s_.size()) - 1;
            else if (rest.starts_with("/*")) at_ = std::min(s_.find("*/", at_ + 2), s_.size() - 2) + 1;
            else if (rest.starts_with("\uFEFF")) at_ += 2;
            else if (!is_space(rest[0])) break;
        }
        return start == 0 || s_.substr(start, at_ - start).contains('\n');
    }
    Kind scan(bool in_template) {
        const size_t start = at_;
        const char   c     = peek();
        if (c == '`' || (c == '}' && in_template)) {
            for (++at_; at_ < s_.size() && peek() != '`'; ++at_) {
                if (peek() == '\\') ++at_;
                else if (peek() == '$' && peek(1) == '{') return at_ += 2, c == '`' ? Kind::template_open : Kind::template_middle;
            }
            return ++at_, c == '`' ? Kind::text : Kind::template_close;
        }
        if (c == '"' || c == '\'') {
            for (++at_; at_ < s_.size() && peek() != c && peek() != '\n'; ++at_)
                if (peek() == '\\') ++at_;
            return ++at_, Kind::text;
        }
        if (is_digit(c) || (c == '.' && is_digit(peek(1)))) {
            const auto exponent = [&] { return (peek() == '+' || peek() == '-') && (s_[at_ - 1] | 32) == 'e' && (s_[start + 1] | 32) != 'x'; };
            while (in_name(peek()) || peek() == '.' || exponent()) ++at_;
            return Kind::number;
        }
        if (in_name(c)) {
            while (in_name(peek())) ++at_;
            return Kind::word;
        }
        if (c == '/' && !after_value(tokens_.size())) {
            bool set = false;  // In `[…]`, a `/` is a usual character.
            for (++at_; at_ < s_.size() && peek() != '\n' && (set || peek() != '/'); ++at_) {
                if (peek() == '\\') ++at_;
                else if (peek() == '[' || peek() == ']') set = peek() == '[';
            }
            for (++at_; in_name(peek());) ++at_;
            return Kind::regex;
        }
        const auto rest = s_.substr(at_);
        const auto mark = std::ranges::find_if(kMarks, [&](auto m) { return rest.starts_with(m) && !(m == "?." && is_digit(peek(2))); });
        at_ += mark == std::end(kMarks) ? 1 : mark->size();
        return Kind::mark;
    }
    // After a value, `/` is a division. In all other places it starts a regular expression.
    [[nodiscard]] bool after_value(size_t count) const {
        if (!count) return false;
        const Token & t = tokens_[count - 1];
        const auto    s = text_of(t);
        if (t.kind == Kind::word) return !one_of(s, "return", "typeof", "case", "in", "of", "instanceof", "new", "delete", "void", "throw", "do", "else", "await", "yield");
        if (t.kind != Kind::mark) return t.kind != Kind::template_open && t.kind != Kind::template_middle;
        return one_of(s, ")", "]", "}") || (one_of(s, "!", "++", "--") && !t.new_line && after_value(count - 1));
    }

    std::string_view   s_;
    size_t             at_ = 0;
    std::vector<Token> tokens_;
};

// --- Grammar ------------------------------------------------------------------------------------------------

// Follows the grammar only as far as necessary to know where each type starts and ends. Each function moves past one part of
// the grammar. Damaged code does not stop it: JavaScriptCore reads the result and reports the error.
class Stripper {
  public:
    Stripper(std::string_view file, std::string_view source)
        : file_(file), source_(source), out_(source), typescript_(file.ends_with(".ts") || file.ends_with(".mts")), tokens_(Scanner(source).run()) {}

    Result<JavaScript> run() {
        while (!at_end()) {
            const size_t before = i_;
            statement(true);
            if (i_ == before) ++i_;
        }
        if (!error_.empty()) return fail("{}", error_);
        const bool fetch = std::ranges::any_of(tokens_, [&](const Token & t) { return one_of(text_of(t), "fetch", "\"fetch\"", "'fetch'"); });
        // The exports come before the imports, so that two files can import each other.
        return JavaScript{ std::format("(function (__import, __exports) {{ 'use strict'; let __d; Object.defineProperties(__exports, Object.getOwnPropertyDescriptors({{ {} }})); {}\n{}\n}})",
                                       exports_, header_, out_),
                           std::move(imports_), fetch };
    }

  private:
    using Names = std::vector<std::string>;

    [[nodiscard]] const Token &    token(size_t ahead = 0) const { return tokens_[std::min(i_ + ahead, tokens_.size() - 1)]; }
    [[nodiscard]] Kind             kind(size_t ahead = 0) const { return token(ahead).kind; }
    [[nodiscard]] std::string_view text_of(const Token & t) const { return source_.substr(t.begin, t.end - t.begin); }
    [[nodiscard]] std::string_view text(size_t ahead = 0) const { return text_of(token(ahead)); }
    [[nodiscard]] bool             at_end() const { return kind() == Kind::end; }
    template <class... S> [[nodiscard]] bool is(S... options) const { return one_of(text(), options...); }
    // A name follows in the same line, so this word is a keyword: `type X`, but not `type = 1`.
    [[nodiscard]] bool before_name() const { return kind(1) == Kind::word && !token(1).new_line && !one_of(text(1), "in", "instanceof", "as", "satisfies", "of"); }
    [[nodiscard]] bool at_function() const { return is("function") || (is("async") && text(1) == "function" && !token(1).new_line); }

    template <class... S> bool eat(S... options) { return is(options...) ? ++i_, true : false; }
    std::string take() { return ++i_, std::string(text_of(tokens_[std::min(i_, tokens_.size()) - 1])); }
    void        skip_pair() { i_ = std::max(i_, token().pair) + 1; }
    // From an opening bracket to the closing one.
    template <class F> void list(std::string_view closing, F item) {
        for (++i_; !at_end() && !eat(closing);) {
            const size_t before = i_;
            item();
            if (!eat(",") && i_ == before) ++i_;
        }
    }

    // Keeps the first error and ends the work.
    void error(std::string_view message, size_t ahead = 0) {
        if (error_.empty() && typescript_) {
            const auto before = source_.substr(0, token(ahead).begin);
            error_ = std::format("SyntaxError: {}:{}:{}: {}", file_, std::ranges::count(before, '\n') + 1, count_chars(before.substr(before.rfind('\n') + 1)) + 1, message);
        }
        i_ = tokens_.size();
    }
    // A limit for code such as "((((((…", which could use all of the stack.
    struct Nesting : NoCopy {
        Stripper & s;
        explicit Nesting(Stripper & stripper) : s(stripper) {
            if (++s.nesting_ > 200) s.error("too many brackets");
        }
        ~Nesting() { --s.nesting_; }
    };

    // Replaces the text from token `first` up to the current token with spaces.
    void remove(size_t first) {
        if (first >= i_ || first >= tokens_.size()) return;
        for (size_t at = tokens_[first].begin; at < tokens_[std::min(i_, tokens_.size()) - 1].end; ++at)
            if (out_[at] != '\n') out_[at] = ' ';
    }
    void remove_types(size_t first) { if (typescript_) remove(first); }
    // The semicolon keeps the statements before and after this one apart.
    void remove_statement(size_t first) {
        eat(";");
        remove(first);
        if (first < tokens_.size() - 1) out_[tokens_[first].begin] = ';';
    }

    // --- Types ---

    // Returns false if there is no type here.
    bool type() {
        eat("|", "&");
        do
            if (!simple_type()) return false;
        while (eat("|", "&"));
        if (is("is") && !token().new_line) return ++i_, type();  // `value is string`
        // `A extends B ? C : D`, or only `A extends B` in a list.
        return !eat("extends") || (type() && (!eat("?") || (type() && eat(":") && type())));
    }
    bool simple_type() {
        const Nesting nesting(*this);
        while (is("keyof", "readonly", "unique", "infer", "asserts", "typeof", "abstract", "new") && !token(1).new_line &&
               (kind(1) == Kind::text || (kind(1) == Kind::word && !one_of(text(1), "is", "extends")) || one_of(text(1), "(", "[", "{", "<")))
            ++i_;
        if (is("<") && !type_list()) return false;  // `<T>(value: T) => T`
        if (is("(")) {
            const bool function = at_parameters();
            skip_pair();
            if (function && eat("=>")) return type();
        } else if (is("{", "[") || kind() == Kind::template_open) {
            skip_pair();
        } else if (kind() == Kind::text || kind() == Kind::number || (is("-") && ++i_)) {
            ++i_;
        } else if (kind() == Kind::word) {
            if (take() == "import" && is("(")) skip_pair();
            while (is(".")) i_ += 2;
            if (is("<") && !token().new_line && !type_list()) return false;
        } else {
            return false;
        }
        while (is("[") && !token().new_line) skip_pair();
        return true;
    }
    // The token after the first name in the brackets: `(a: T)`, `({ a, b }, c)`. Empty if there is no name.
    [[nodiscard]] std::string_view after_first_name() const { return one_of(text(1), "{", "[") ? text(token(1).pair + 1 - i_) : kind(1) == Kind::word ? text(2) : ""; }
    // `(a: T) => U` and `() => U`, but not `(U)`.
    [[nodiscard]] bool at_parameters() const {
        return one_of(text(1), ")", "...") || one_of(after_first_name(), ":", ",", "?", "=") || (after_first_name() == ")" && text(token().pair + 1 - i_) == "=>");
    }
    // `<A, B extends C = D>`. A value has no `=` here: `a < b, c = d > (e)` is two comparisons.
    bool type_list(bool of_value = false) {
        for (++i_; !eat(">");) {
            while (is("const", "in", "out") && kind(1) == Kind::word) ++i_;
            if (!type() || (!of_value && eat("=") && !type()) || (!eat(",") && !is(">"))) return false;
        }
        return true;
    }
    void expect(bool type) {
        if (!type) error("cannot read this type");
    }
    // The type after a name: `: T`, `?: T`, `!: T`.
    void annotation() {
        const size_t start = i_;
        if (!token().new_line) eat("?", "!");
        if (eat(":")) expect(type());
        remove_types(start);
    }
    void generics() {
        const size_t start = i_;
        if (is("<")) expect(type_list());
        remove_types(start);
    }

    // --- Expressions ---

    void expression() {
        do assignment();
        while (eat(","));
    }
    // An expression without a comma. `then` is the part between `?` and `:`. There, `(a) : b => c` is not a function with a type.
    void assignment(bool then = false) {
        const Nesting nesting(*this);
        do {
            while (is("!", "~", "+", "-", "++", "--", "...", "typeof", "void", "delete", "await", "yield", "new")) {
                if (is("new") && text(1) == ".") ++i_;  // `new.target`
                if (take() != "yield") continue;
                if (token().new_line) return;
                eat("*");
            }
            if (!operand(then)) return;
            suffixes();
        } while (binary_operator());
        if (eat("?")) {
            assignment(true);
            if (eat(":")) assignment(then);
        }
    }
    bool binary_operator() {
        if (eat(">")) {
            while (is(">", "=", "==", "===") && token().begin == tokens_[i_ - 1].end) ++i_;  // `>>`, `>=`, `>>>=`
            return true;
        }
        return eat("+", "-", "*", "/", "%", "**", "&", "|", "^", "&&", "||", "??", "==", "!=", "===", "!==", "<", "<=", "<<", "in", "instanceof") ||
               eat("=", "+=", "-=", "*=", "/=", "%=", "**=", "<<=", "&=", "|=", "^=", "&&=", "||=", "?\?=");
    }
    bool operand(bool then = false) {
        const auto item = [&] { assignment(); };
        if (kind() == Kind::template_open) {
            do ++i_, expression();
            while (kind() == Kind::template_middle);
            return kind() == Kind::template_close && ++i_;
        }
        if (at_function()) return function(), true;
        if (is("class")) return class_body(), true;
        if (arrow(then)) return true;
        if (is("<")) return generics(), operand(then);  // `<T>value`
        if (is("(")) return list(")", item), true;
        if (is("[")) return list("]", item), true;
        if (is("{")) return object(), true;
        return kind() <= Kind::regex && ++i_;
    }
    void suffixes() {
        for (;;) {
            const size_t start = i_;
            if (eat(".", "?.")) {
                if (kind() == Kind::word) ++i_;
            } else if (is("(", "[") || text().starts_with('`')) {
                operand(true);
            } else if (token().new_line && is("!", "++", "--", "as", "satisfies")) {
                return;
            } else if (eat("++", "--")) {
            } else if (typescript_ && eat("!")) {
                remove(start);
            } else if (typescript_ && eat("as", "satisfies")) {
                expect(type());
                remove(start);
                // Without the type, a bracket in the next line would belong to this value.
                if (token().new_line && start < i_ && (is("(", "[") || text().starts_with('`'))) return void(out_[tokens_[start].begin] = ';');
            } else if (typescript_ && is("<")) {
                // `new Map<string, number>()`, or a comparison. The next token decides, as in TypeScript.
                const bool types = type_list(true) && (token().new_line || is("(") || text().starts_with('`') || kind() == Kind::end ||
                                                   (kind() == Kind::mark && !is("[", "{", "!", "~", "+", "-", "<", ">")));
                if (!types) return void(i_ = start);
                remove(start);
            } else {
                return;
            }
        }
    }

    // `x => …`, `(x: T): U => …`, `async <T>(x: T) => …`
    bool arrow(bool then) {
        const size_t start = i_;
        if (is("async") && !token(1).new_line && (one_of(text(1), "(", "<") || before_name())) ++i_;
        if (kind() == Kind::word && text(1) == "=>") {
            ++i_;
        } else {
            const size_t head = i_;
            if (is("<") && !type_list()) return i_ = start, false;
            const size_t open = i_;
            // After `?`, only `()` and `(a: T)` start a function with a type. `(a) : b` is a value and the other branch.
            const bool sure = !then || one_of(text(1), ")", "...") || one_of(after_first_name(), ":", "?");
            if (is("(")) skip_pair();
            if (is(":") && typescript_ && sure) ++i_, type();
            if (!is("=>") || i_ == open) return i_ = start, false;
            const size_t end = i_;
            i_ = head;
            signature();
            // JavaScript does not accept a line break after `async` or before `=>`, so the brackets move.
            if (head != start) move_over_break(tokens_[open].begin, tokens_[head].begin);
            move_over_break(tokens_[tokens_[open].pair].begin, tokens_[end - 1].end - 1);
        }
        if (!eat("=>")) return true;
        if (is("{")) block();
        else assignment(then);
        return true;
    }
    void move_over_break(size_t from, size_t to) {
        if (source_.substr(std::min(from, to), std::max(from, to) - std::min(from, to)).contains('\n')) std::swap(out_[from], out_[to]);
    }
    // `<T>(a: A, b?: B): C`
    void signature() {
        generics();
        if (is("(")) list(")", [&] { parameter(); });
        annotation();
    }
    void parameter() {
        const size_t start = i_;
        if (typescript_ && is("public", "private", "protected", "readonly", "override") && (before_name() || one_of(text(1), "{", "["))) return error("TypeScript parameter properties are not supported");
        if (is("this") && text(1) == ":") {  // Only a type, not a parameter.
            ++i_;
            annotation();
            eat(",");
            return remove(start);
        }
        eat("...");
        binding(nullptr);
        annotation();
        if (eat("=")) assignment();
    }
    // Returns the name. A function without a body is only a type.
    std::string function() {
        const size_t start = i_;
        eat("async");
        ++i_;
        eat("*");
        std::string name = kind() == Kind::word ? take() : "";
        signature();
        if (is("{")) return block(), name;
        return remove_statement(start), "";
    }
    void object() {
        list("}", [&] {
            if (eat("...")) return assignment();
            while (is("get", "set", "async") && !one_of(text(1), "(", ":", ",", "}", "=", "<")) ++i_;
            eat("*");
            key();
            if (is("(", "<")) {
                signature();
                if (is("{")) block();
            } else if (eat(":", "=")) {
                assignment();
            }
        });
    }
    // The name of a member: `name`, `"name"`, `#name`, or `[expression]`.
    void key() {
        if (is("[")) operand();
        else ++i_;
    }
    // The names that `const` or a parameter declares: `a`, `{ a, b: c = 1, ...d }`, `[a, , b]`.
    void binding(Names * names) {
        const Nesting nesting(*this);
        const auto    value = [&] {
            eat("...");
            binding(names);
            if (eat("=")) assignment();
        };
        if (is("[")) {
            list("]", value);
        } else if (is("{")) {
            list("}", [&] {
                if (is("...") || one_of(text(1), ",", "}", "=")) return value();
                key();
                if (eat(":")) value();
            });
        } else if (kind() == Kind::word) {
            const auto name = take();
            if (names) names->push_back(name);
        }
    }

    // Returns the name.
    std::string class_body() {
        ++i_;
        std::string name = kind() == Kind::word && !is("extends", "implements") ? take() : "";
        generics();
        if (eat("extends")) operand(), suffixes(), generics();
        const size_t start = i_;
        if (eat("implements")) types();
        remove_types(start);
        if (is("{")) list("}", [&] { member(); });
        return name;
    }
    void types() {
        do expect(type());
        while (eat(","));
    }
    void member() {
        const size_t start = i_;
        if (eat(";")) return;
        if (is("static") && text(1) == "{") return ++i_, block();
        bool only_type = false;
        while (is("static", "async", "get", "set", "accessor", "public", "private", "protected", "readonly", "override", "abstract", "declare") &&
               !one_of(text(1), "(", "=", ";", ":", "?", "!", "}", "<")) {
            const size_t word = i_;
            only_type |= is("abstract", "declare");
            if (!eat("static", "async", "get", "set", "accessor")) ++i_, remove_types(word);
        }
        if (is("[") && kind(1) == Kind::word && text(2) == ":") {  // `[key: string]: T`
            skip_pair();
            only_type = true;
        } else {
            eat("*");
            key();
        }
        if (one_of(text(1), "(", "<")) {
            const size_t mark = i_;
            if (eat("?", "!")) remove_types(mark);
        }
        if (is("(", "<")) {
            signature();
            if (is("{")) block();
            else only_type = true;
        } else {
            annotation();
            if (eat("=")) assignment();
        }
        if (only_type && typescript_) remove_statement(start);
        else eat(";");
    }

    // --- Statements ---

    void block() {
        list("}", [&] { statement(false); });
    }
    void variables(Names * names) {
        do {
            binding(names);
            annotation();
            if (eat("=")) assignment();
        } while (eat(","));
    }
    // `if (…)`, `else`, `try`, and others count as statements of their own, because the next statement does not need them.
    // `names` gets the names that the statement declares.
    void statement(bool top, Names * names = nullptr) {
        const Nesting nesting(*this);
        const size_t  start = i_;
        const auto    is_word = [&](auto... words) { return kind() == Kind::word && is(words...); };
        if (is("{")) return block();
        if (top && is_word("import") && !one_of(text(1), "(", ".")) return import_from();
        if (top && is_word("export")) return export_from();
        if (typescript_ && kind() == Kind::word && only_types()) return remove_statement(start);
        if (at_function()) {
            const auto name = function();
            if (names && !name.empty()) names->push_back(name);
            return;
        }
        if (is_word("class")) {
            const auto name = class_body();
            if (names && !name.empty()) names->push_back(name);
            return;
        }
        if (eat("const", "let", "var")) {
            variables(names);
        } else if (is_word("if", "while", "with", "switch", "for", "catch") && one_of(text(1), "(", "await")) {
            const bool declares = take() == "catch";
            eat("await");
            list(")", [&] {
                if (declares || eat("const", "let", "var")) return variables(nullptr);
                if (!eat(";", "of", "in")) expression();
            });
            return;
        } else if (eat("else", "do", "try", "finally")) {
            return;
        } else if (eat("case")) {
            assignment(true);
            return void(eat(":"));
        } else if (kind() == Kind::word && text(1) == ":") {
            return void(i_ += 2);  // A label, or `default:`.
        } else {
            if (eat("return", "throw", "break", "continue", "debugger") && token().new_line) return;
            if (!is(";", "}")) expression();
        }
        eat(";");
    }
    // Moves past a declaration that has only types. Returns false if the statement is code.
    bool only_types() {
        if ((is("enum") && before_name()) || (is("const") && text(1) == "enum")) return error("TypeScript enums are not supported", is("const")), true;
        if (is("namespace", "module") && (before_name() || (is("module") && kind(1) == Kind::text && !token(1).new_line))) return error("TypeScript namespaces are not supported"), true;
        if (is("abstract") && text(1) == "class") {
            ++i_;
            remove(i_ - 1);
            return false;
        }
        if (is("interface") && before_name()) {
            i_ += 2;
            if (is("<")) expect(type_list());
            if (eat("extends")) types();
            if (is("{")) skip_pair();
            return true;
        }
        if (is("type") && before_name() && one_of(text(2), "=", "<")) {
            i_ += 2;
            if (is("<")) expect(type_list());
            return expect(eat("=") && type()), true;
        }
        if (!is("declare") || !before_name()) return false;
        ++i_;
        if (!is("global", "namespace", "module", "enum") && text(1) != "enum") return statement(false), true;
        do ++i_;
        while (!is("{", ";") && !token().new_line && !at_end());
        if (is("{")) skip_pair();
        return true;
    }

    // Moves past `"name" with { … }` and returns the name.
    std::string module_name() {
        if (kind() != Kind::text) return error("expected module specifier string"), "";
        const auto name = take();
        if (is("with", "assert") && text(1) == "{") ++i_, skip_pair();
        return name.substr(1, name.size() - 2);
    }
    std::string from(std::string_view statement) { return eat("from") ? module_name() : (error(std::format("expected 'from' in {}", statement)), ""); }
    void add_import(std::string_view start, const std::string & module) {
        if (!std::ranges::contains(imports_, module)) imports_.push_back(module);
        header_ += std::format("{}__import({}); ", start, json::quote(module));
    }
    void add_export(std::string_view name, std::string_view value) { exports_ += std::format("get {}() {{ return {}; }}, ", name, value); }

    // `{ a, type B, c as d }`: calls `item("a", "a")` and `item("c", "d")`. Returns false if all of the names are types.
    template <class F> bool names(F item) {
        bool values = false, types = false;
        list("}", [&] {
            const bool type = is("type") && kind(1) <= Kind::text && text(1) != "as";
            if (type) ++i_;
            const auto name  = take();
            const auto other = eat("as") ? take() : name;
            (type ? types : values) = true;
            if (!type) item(name, other);
        });
        return values || !types;
    }
    // The imports move to the first line, because JavaScript runs them before all other code.
    void import_from() {
        const size_t start = i_++;
        if (kind() == Kind::text) {
            add_import("", module_name());
            return remove_statement(start);
        }
        bool        used = !(is("type") && (one_of(text(1), "{", "*") || (kind(1) == Kind::word && (text(1) != "from" || text(2) == "from"))) && ++i_);
        std::string locals, all;
        if (kind() == Kind::word) {
            if (text(1) == "=") return error("import = require() is not supported");
            locals = std::format("default: {}, ", take());
            eat(",");
        }
        if (eat("*")) {
            eat("as");
            all = take();
        } else if (is("{")) {
            const bool values = names([&](const std::string & name, const std::string & local) { locals += std::format("{}: {}, ", name, local); });
            used              = used && (values || !locals.empty());
        }
        const auto module = from("import statement");
        remove_statement(start);
        if (used && !all.empty()) add_import(std::format("const {} = ", all), module);
        if (used && (all.empty() || !locals.empty())) add_import(std::format("const {{ {}}} = ", locals), module);
    }
    void export_from() {
        const size_t start = i_++;
        if (is("=", "import")) return error("export = is not supported");
        const bool only_types = is("type") && one_of(text(1), "{", "*") && ++i_;
        const auto import     = [&] {  // Returns the name of a new variable for the other module.
            const auto module = from(only_types ? "export type *" : "export *");
            const auto value  = std::format("__{}", ++values_);
            if (!only_types) add_import(std::format("const {} = ", value), module);
            return value;
        };
        if (eat("*")) {
            const auto name  = eat("as") ? take() : "";
            const auto value = import();
            remove_statement(start);
            if (only_types) return;
            if (!name.empty()) return add_export(name, value);
            header_ += std::format("{{ const {{ default: _, ...all }} = {}; Object.assign(__exports, all); }} ", value);
        } else if (is("{")) {
            std::vector<std::pair<std::string, std::string>> pairs;
            const bool        values = names([&](const std::string & name, const std::string & other) { pairs.emplace_back(name, other); });
            const std::string module = is("from") && values ? import() + "." : "";
            if (eat("from")) module_name();
            remove_statement(start);
            // Without the types, a name can be missing here: `export { SomeInterface }`.
            for (const auto & [name, other] : pairs)
                if (!only_types) add_export(other, module.empty() ? std::format("typeof {0} === 'undefined' ? undefined : {0}", name) : module + name);
        } else {
            const bool is_default = eat("default");
            remove(start);
            const auto use_default = [&] {
                out_.replace(tokens_[start].begin, 5, "__d =");  // This has the length of `export`, so the positions stay.
                add_export("default", "__d");
            };
            const size_t first = i_;
            if (is_default && !at_function() && !is("class", "abstract", "interface")) {
                use_default();
                assignment();
                return void(eat(";"));
            }
            Names declared;
            statement(true, &declared);
            if (!is_default) {
                for (const auto & name : declared) add_export(name, name);
            } else if (!declared.empty()) {
                add_export("default", declared[0]);
            } else if (first < tokens_.size() && out_[tokens_[first].begin] != ';') {
                use_default();  // A function or a class without a name.
            }
        }
    }

    std::string_view         file_, source_;
    std::string              out_, header_, exports_, error_;
    bool                     typescript_;
    std::vector<Token>       tokens_;
    size_t                   i_       = 0;
    int                      nesting_ = 0, values_ = 0;
    std::vector<std::string> imports_;
};

}  // namespace

Result<JavaScript> to_javascript(std::string_view file, std::string_view source) { return Stripper(file, source).run(); }

}  // namespace cex
