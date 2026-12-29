// Saves and loads structs without code for each struct. Describe the members once, next to the type:
//
//   struct Term { std::string term; std::vector<std::string> sounds_like; };
//   template <> inline constexpr auto kFields<Term> = std::tuple{ Field{ "term", &Term::term }, Field{ "sounds", &Term::sounds_like } };
//
//   std::string text = to_json(term);
//   std::optional<Term> term = from_json<Term>(text);
//
// This works for bool, numbers, text, `Named` enumerations, `Textual` types, optionals, vectors, and described structs.
// A member that is missing or damaged keeps its default value. `Sparse{ ... }` in place of `Field{ ... }` leaves the member
// out of the JSON while it has its default value.
#pragma once
#include "core.hpp"
#include "json.hpp"

#include <tuple>

namespace cex {

template <class S, class T> struct Field {
    std::string_view name;
    T S::*           member;
    bool (*valid)(const T &) = nullptr;  // A value that is not valid does not load.
    std::string_view expected = {};      // What is valid, for a message: "26|28|30".
};
template <class S, class T> Field(const char *, T S::*) -> Field<S, T>;
template <class S, class T> Field(const char *, T S::*, std::type_identity_t<bool (*)(const T &)>, const char * = "") -> Field<S, T>;
template <class S, class T> struct Sparse : Field<S, T> {
    constexpr Sparse(const char * name, T S::* member) : Field<S, T>{ name, member } {}
    constexpr bool unset(const S & s) const { return s.*(this->member) == T{}; }
};

template <class S> inline constexpr auto kFields = nullptr;
template <class S>
concept Described = std::is_class_v<S> && !std::same_as<std::remove_cvref_t<decltype(kFields<S>)>, std::nullptr_t>;

// A type with a text form of its own.
template <class T>
concept Textual = requires(const T & v, std::string_view s) {
    { v.text() } -> std::convertible_to<std::string>;
    { T::parse(s) } -> std::same_as<std::optional<T>>;
};

template <Described S, class F> constexpr void for_each_field(F && f) {
    const auto & [... field] = kFields<S>;
    (f(field), ...);
}

namespace detail {
template <class T> inline constexpr bool kIsVector = false;
template <class T> inline constexpr bool kIsVector<std::vector<T>> = true;
template <class T> inline constexpr bool kIsOptional = false;
template <class T> inline constexpr bool kIsOptional<std::optional<T>> = true;
}  // namespace detail

template <class T> void to_json(json::Writer & w, const T & v) {
    if constexpr (Named<T>) {
        w.item(name_of(v));
    } else if constexpr (Textual<T>) {
        w.item(v.text());
    } else if constexpr (detail::kIsOptional<T>) {
        if (v) to_json(w, *v);
        else w.item(nullptr);
    } else if constexpr (detail::kIsVector<T>) {
        w.open('[');
        for (const auto & x : v) to_json(w, x);
        w.close();
    } else if constexpr (Described<T>) {
        w.open();
        for_each_field<T>([&](const auto & f) {
            if constexpr (requires { f.unset(v); })
                if (f.unset(v)) return;
            to_json(w.key(f.name), v.*f.member);
        });
        w.close();
    } else {
        w.item(v);
    }
}
template <class T> std::string to_json(const T & v) {
    json::Writer w;
    to_json(w, v);
    return w.text();
}

template <class T> bool from_json(const json::Value & j, T & out) {
    if constexpr (Named<T>) {
        const auto v = j.string() ? parse_name<T>(*j.string()) : std::nullopt;
        return v ? out = *v, true : false;
    } else if constexpr (Textual<T>) {
        auto v = j.string() ? T::parse(*j.string()) : std::nullopt;
        return v ? out = std::move(*v), true : false;
    } else if constexpr (detail::kIsOptional<T>) {
        if (std::holds_alternative<std::nullptr_t>(j.v)) return out.reset(), true;
        typename T::value_type v{};
        return from_json(j, v) ? out = std::move(v), true : false;
    } else if constexpr (detail::kIsVector<T>) {
        if (!j.array()) return false;
        out.clear();
        for (const auto & item : *j.array()) {
            typename T::value_type v{};
            if (from_json(item, v)) out.push_back(std::move(v));
        }
        return true;
    } else if constexpr (Described<T>) {
        if (!j.object()) return false;
        for_each_field<T>([&](const auto & f) {
            const json::Value * member = j.find(f.name);
            auto                v      = out.*f.member;
            if (member && from_json(*member, v) && (!f.valid || f.valid(v))) out.*f.member = std::move(v);
        });
        return true;
    } else if constexpr (std::same_as<T, bool>) {
        return j.boolean() ? out = *j.boolean(), true : false;
    } else if constexpr (std::is_arithmetic_v<T>) {
        const double * d = j.number();
        if (!d || (std::is_integral_v<T> && (*d < static_cast<double>(std::numeric_limits<T>::min()) || *d >= static_cast<double>(std::numeric_limits<T>::max()) + 1))) return false;
        return out = static_cast<T>(*d), true;
    } else {
        return j.string() ? out = *j.string(), true : false;
    }
}
template <class T> std::optional<T> from_json(std::string_view text) {
    const auto j = json::parse(text);
    T          v{};
    return j && from_json(*j, v) ? std::optional(std::move(v)) : std::nullopt;
}

}  // namespace cex
