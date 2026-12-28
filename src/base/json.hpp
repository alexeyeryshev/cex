// A JSON reader that makes a tree, and a writer that makes text.
#pragma once
#include "text.hpp"

#include <charconv>
#include <cmath>
#include <cstdint>
#include <format>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace cex::json {

struct Value;
using Array  = std::vector<Value>;
using Object = std::map<std::string, Value, std::less<>>;
struct Value {
    std::variant<std::nullptr_t, bool, double, std::string, Array, Object> v;

    const Value * find(std::string_view key) const {
        const auto * o = std::get_if<Object>(&v);
        if (!o) return nullptr;
        const auto it = o->find(key);
        return it == o->end() ? nullptr : &it->second;
    }
    // The value as one type, or null.
    const std::string * string() const { return std::get_if<std::string>(&v); }
    const double *      number() const { return std::get_if<double>(&v); }
    const bool *        boolean() const { return std::get_if<bool>(&v); }
    const Array *       array() const { return std::get_if<Array>(&v); }
    const Object *      object() const { return std::get_if<Object>(&v); }

    // A member of an object. A missing member, or a member of another type, reads as the fallback.
    std::string str(std::string_view key, std::string_view fallback = {}) const {
        const Value * f = find(key);
        return std::string(f && f->string() ? std::string_view(*f->string()) : fallback);
    }
    int64_t num(std::string_view key, int64_t fallback = 0) const {
        const Value * f = find(key);
        const auto *  d = f ? f->number() : nullptr;
        return d && *d >= -9e15 && *d <= 9e15 ? static_cast<int64_t>(*d) : fallback;
    }
    double real(std::string_view key, double fallback = 0) const {
        const Value * f = find(key);
        return f && f->number() ? *f->number() : fallback;
    }
    bool flag(std::string_view key, bool fallback = false) const {
        const Value * f = find(key);
        return f && f->boolean() ? *f->boolean() : fallback;
    }
    const Array & list(std::string_view key) const {
        static const Array empty;
        const Value *      f = find(key);
        return f && f->array() ? *f->array() : empty;
    }
};

class Parser {
  public:
    explicit Parser(std::string_view s, bool strict = false) : p_(s.data()), end_(s.data() + s.size()), strict_(strict) {}
    std::optional<Value> parse() {
        auto v = value(0);
        space();
        return v && p_ == end_ ? std::move(v) : std::nullopt;
    }

  private:
    void space() { while (p_ < end_ && (*p_ == ' ' || *p_ == '\n' || *p_ == '\t' || *p_ == '\r')) ++p_; }
    bool eat(char c) { space(); return p_ < end_ && *p_ == c ? ++p_, true : false; }
    bool word(std::string_view w) {
        if (std::string_view(p_, static_cast<size_t>(end_ - p_)).starts_with(w)) return p_ += w.size(), true;
        return false;
    }
    std::optional<unsigned> hex4() {
        unsigned u = 0;
        if (end_ - p_ < 4) return {};
        const auto r = std::from_chars(p_, p_ + 4, u, 16);
        if (r.ec != std::errc{} || r.ptr != p_ + 4) return {};
        p_ += 4;
        return u;
    }
    std::optional<std::string> string() {  // After the opening quote.
        std::string o;
        while (p_ < end_) {
            const char * run = p_;
            while (p_ < end_ && *p_ != '"' && *p_ != '\\' && !(strict_ && static_cast<unsigned char>(*p_) < 0x20)) ++p_;
            o.append(run, p_);
            if (p_ == end_) return {};
            if (*p_ == '"') return ++p_, o;
            if (*p_++ != '\\' || p_ == end_) return {};
            switch (const char c = *p_++) {
                case '"': case '\\': case '/': o += c; break;
                case 'b': o += '\b'; break;
                case 'f': o += '\f'; break;
                case 'n': o += '\n'; break;
                case 'r': o += '\r'; break;
                case 't': o += '\t'; break;
                case 'u': {
                    auto u = hex4();
                    if (!u) return {};
                    if (*u >= 0xD800 && *u < 0xDC00) {
                        const auto low = word("\\u") ? hex4() : std::nullopt;
                        if (!low || *low < 0xDC00 || *low > 0xDFFF) return {};
                        u = 0x10000 + ((*u - 0xD800) << 10) + (*low - 0xDC00);
                    } else if (*u >= 0xDC00 && *u < 0xE000) {
                        return {};
                    }
                    append(o, *u);
                    break;
                }
                default: return {};
            }
        }
        return {};
    }
    std::optional<Value> value(int depth) {
        if (depth > 128) return {};
        space();
        if (p_ == end_) return {};
        if (eat('{')) {
            Object o;
            if (eat('}')) return Value{ std::move(o) };
            do {
                if (!eat('"')) return {};
                auto k = string();
                if (!k || !eat(':')) return {};
                auto v = value(depth + 1);
                if (!v || (strict_ && o.contains(*k))) return {};
                o.insert_or_assign(std::move(*k), std::move(*v));
            } while (eat(','));
            return eat('}') ? std::optional(Value{ std::move(o) }) : std::nullopt;
        }
        if (eat('[')) {
            Array a;
            if (eat(']')) return Value{ std::move(a) };
            do {
                auto v = value(depth + 1);
                if (!v) return {};
                a.push_back(std::move(*v));
            } while (eat(','));
            return eat(']') ? std::optional(Value{ std::move(a) }) : std::nullopt;
        }
        if (eat('"')) {
            auto s = string();
            return s ? std::optional(Value{ std::move(*s) }) : std::nullopt;
        }
        if (word("true")) return Value{ true };
        if (word("false")) return Value{ false };
        if (word("null")) return Value{ nullptr };
        const char * start = p_;
        while (p_ < end_ && ((*p_ >= '0' && *p_ <= '9') || *p_ == '-' || *p_ == '+' || *p_ == '.' || *p_ == 'e' || *p_ == 'E')) ++p_;
        const std::string_view number(start, p_);
        const auto             d = parse_double(number);
        if (!d || number[0] == '+' || number[0] == '.') return {};
        return Value{ *d };
    }

    const char * p_, * end_;
    bool         strict_;
};

inline std::optional<Value> parse(std::string_view s) { return Parser(s).parse(); }
// For text from other programs that must have one meaning: refuses a key that comes twice, and control characters in strings.
inline std::optional<Value> parse_strict(std::string_view s) { return Parser(s, true).parse(); }

inline std::string quote(std::string_view s) {
    std::string o = "\"";
    for (const char c : s) {
        if (c == '"' || c == '\\') (o += '\\') += c;
        else if (c == '\n') o += "\\n";
        else if (static_cast<unsigned char>(c) < 0x20) std::format_to(std::back_inserter(o), "\\u{:04x}", static_cast<unsigned>(c));
        else o += c;
    }
    return o += '"';
}

// Writes JSON in order: `Writer w; w.open(); w("id", 3)("name", "x"); w.open("tags", '['); w.item("a"); w.close(); w.close();`
// `base/fields.hpp` writes and reads whole structs.
class Writer {
  public:
    Writer & open(char bracket = '{') { return start(), push(bracket); }
    Writer & open(std::string_view key, char bracket = '{') { return start(key), push(bracket); }
    Writer & close() {
        out_ += open_.back() == '{' ? '}' : ']';
        open_.pop_back();
        first_ = false;
        return *this;
    }
    template <class T> Writer & operator()(std::string_view key, const T & value) { return start(key), put(value), *this; }
    template <class T> Writer & item(const T & value) { return start(), put(value), *this; }
    // The next item becomes the value of this key.
    Writer & key(std::string_view name) { return start(name), first_ = true, *this; }
    // Text that is JSON already.
    Writer & raw(std::string_view key, std::string_view json) { return start(key), out_ += json, *this; }
    Writer & raw_item(std::string_view json) { return start(), out_ += json, *this; }

    [[nodiscard]] const std::string & text() const { return out_; }

  private:
    void start() {
        if (!first_) out_ += ',';
        first_ = false;
    }
    void start(std::string_view key) { start(), (out_ += quote(key)) += ':'; }
    Writer & push(char bracket) {
        out_ += bracket;
        open_ += bracket;
        first_ = true;
        return *this;
    }
    template <class T> void put(const T & v) {
        if constexpr (std::same_as<T, bool>) out_ += v ? "true" : "false";
        else if constexpr (std::same_as<T, std::nullptr_t>) out_ += "null";
        else if constexpr (std::is_integral_v<T>) std::format_to(std::back_inserter(out_), "{}", v);
        else if constexpr (std::is_floating_point_v<T>) std::isfinite(v) ? void(std::format_to(std::back_inserter(out_), "{}", v)) : void(out_ += "null");
        else if constexpr (requires { v.has_value(); *v; }) v ? put(*v) : void(out_ += "null");
        else out_ += quote(v);
    }
    std::string out_, open_;
    bool        first_ = true;
};

inline void print(Writer & w, const Value & value) {
    std::visit([&]<class T>(const T & v) {
        if constexpr (std::same_as<T, Array>) {
            w.open('[');
            for (const auto & item : v) print(w, item);
            w.close();
        } else if constexpr (std::same_as<T, Object>) {
            w.open();
            for (const auto & [key, item] : v) print(w.key(key), item);
            w.close();
        } else {
            w.item(v);
        }
    }, value.v);
}
inline std::string print(const Value & value) {
    Writer w;
    print(w, value);
    return w.text();
}

}  // namespace cex::json
