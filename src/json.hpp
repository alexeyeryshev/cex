// A small JSON reader for `cex import-hex` and string escaping for `--json` output.
#pragma once
#include <charconv>
#include <cstdint>
#include <cstdlib>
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
    std::string str(std::string_view key) const {
        const Value * f = find(key);
        const auto *  s = f ? std::get_if<std::string>(&f->v) : nullptr;
        return s ? *s : std::string();
    }
    int64_t num(std::string_view key) const {
        const Value * f = find(key);
        const auto *  d = f ? std::get_if<double>(&f->v) : nullptr;
        return d && *d >= -9e15 && *d <= 9e15 ? static_cast<int64_t>(*d) : 0;
    }
};

class Parser {
  public:
    explicit Parser(std::string_view s) : p_(s.data()), end_(s.data() + s.size()) {}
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
    static void utf8(std::string & o, unsigned c) {
        if (c < 0x80) o += static_cast<char>(c);
        else if (c < 0x800) (o += static_cast<char>(0xC0 | c >> 6)) += static_cast<char>(0x80 | (c & 63));
        else if (c < 0x10000) ((o += static_cast<char>(0xE0 | c >> 12)) += static_cast<char>(0x80 | (c >> 6 & 63))) += static_cast<char>(0x80 | (c & 63));
        else (((o += static_cast<char>(0xF0 | c >> 18)) += static_cast<char>(0x80 | (c >> 12 & 63))) += static_cast<char>(0x80 | (c >> 6 & 63))) += static_cast<char>(0x80 | (c & 63));
    }
    std::optional<std::string> string() {  // After the opening quote.
        std::string o;
        while (p_ < end_) {
            const char * run = p_;
            while (p_ < end_ && *p_ != '"' && *p_ != '\\') ++p_;
            o.append(run, p_);
            if (p_ == end_) return {};
            if (*p_++ == '"') return o;
            if (p_ == end_) return {};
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
                    utf8(o, *u);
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
                if (!v) return {};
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
        // libc++ has `from_chars` for double only on macOS 26 and later, so copy the number for `strtod`.
        const char * start = p_;
        while (p_ < end_ && ((*p_ >= '0' && *p_ <= '9') || *p_ == '-' || *p_ == '+' || *p_ == '.' || *p_ == 'e' || *p_ == 'E')) ++p_;
        const std::string number(start, p_);
        char *            stop = nullptr;
        const double      d    = std::strtod(number.c_str(), &stop);
        if (number.empty() || number[0] == '+' || number[0] == '.' || *stop) return {};
        return Value{ d };
    }

    const char * p_, * end_;
};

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

}  // namespace cex::json
