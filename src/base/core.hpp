// Vocabulary types that every module uses.
#pragma once
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace cex {

struct Error {
    std::string message;
    bool        operator==(const Error &) const = default;
};
template <class T = void> using Result = std::expected<T, Error>;

// `return fail("cannot open {}", path);`
template <class... A> [[nodiscard]] std::unexpected<Error> fail(std::format_string<A...> f, A &&... a) {
    return std::unexpected(Error{ std::format(f, std::forward<A>(a)...) });
}

struct NoCopy {
    NoCopy()                           = default;
    NoCopy(const NoCopy &)             = delete("this object has one owner");
    NoCopy & operator=(const NoCopy &) = delete("this object has one owner");
};

// Runs a function at the end of the scope.
template <class F> struct [[nodiscard]] Defer : NoCopy {
    F run;
    explicit Defer(F f) : run(std::move(f)) {}
    ~Defer() { run(); }
};

// A function object that can own things that cannot be copied. libc++ does not have `move_only_function` yet.
template <class Signature> class Fn;
template <class R, class... A> class Fn<R(A...)> {
  public:
    Fn() = default;
    Fn(std::nullptr_t) {}
    template <class F>
        requires(!std::same_as<std::decay_t<F>, Fn> && std::is_invocable_r_v<R, std::decay_t<F> &, A...>)
    Fn(F && f) {
        using T = std::decay_t<F>;
        if constexpr (sizeof(T) <= sizeof(buffer_) && alignof(T) <= alignof(std::max_align_t) && std::is_nothrow_move_constructible_v<T>) {
            new (buffer_) T(std::forward<F>(f));
            ops_ = &kInline<T>;
        } else {
            new (buffer_) T *(new T(std::forward<F>(f)));
            ops_ = &kHeap<T>;
        }
    }
    Fn(Fn && o) noexcept : ops_(std::exchange(o.ops_, nullptr)) {
        if (ops_) ops_->move(o.buffer_, buffer_);
    }
    Fn & operator=(Fn && o) noexcept {
        if (this != &o) {
            this->~Fn();
            new (this) Fn(std::move(o));
        }
        return *this;
    }
    ~Fn() {
        if (ops_) ops_->destroy(buffer_);
    }
    explicit operator bool() const { return ops_ != nullptr; }
    R operator()(A... a) const { return ops_->call(buffer_, std::forward<A>(a)...); }

  private:
    struct Ops {
        R (*call)(void *, A &&...);
        void (*move)(void * from, void * to) noexcept;
        void (*destroy)(void *) noexcept;
    };
    template <class T> static constexpr Ops kInline{
        [](void * p, A &&... a) -> R { return static_cast<R>((*static_cast<T *>(p))(std::forward<A>(a)...)); },
        [](void * from, void * to) noexcept {
            new (to) T(std::move(*static_cast<T *>(from)));
            static_cast<T *>(from)->~T();
        },
        [](void * p) noexcept { static_cast<T *>(p)->~T(); },
    };
    template <class T> static constexpr Ops kHeap{
        [](void * p, A &&... a) -> R { return static_cast<R>((**static_cast<T **>(p))(std::forward<A>(a)...)); },
        [](void * from, void * to) noexcept { new (to) T *(*static_cast<T **>(from)); },
        [](void * p) noexcept { delete *static_cast<T **>(p); },
    };
    const Ops *                                 ops_ = nullptr;
    alignas(std::max_align_t) mutable std::byte buffer_[4 * sizeof(void *)];
};

// Names of the values of an enumeration, for files, commands, and logs. Specialize `kNames` next to each type:
//   template <> inline constexpr auto kNames<Theme> = names<Theme>({ { Theme::dark, "dark" }, ... });
template <class E> struct Name {
    E                value;
    std::string_view text;
};
template <class E, size_t N> consteval std::array<Name<E>, N> names(const Name<E> (&list)[N]) { return std::to_array(list); }
template <class E> inline constexpr auto kNames = nullptr;
template <class E>
concept Named = std::is_enum_v<E> && !std::same_as<std::remove_cvref_t<decltype(kNames<E>)>, std::nullptr_t>;

template <Named E> constexpr std::string_view name_of(E value) {
    for (const auto & [v, text] : kNames<E>)
        if (v == value) return text;
    return {};
}
// The first name of a value is the canonical name; more names for the same value are aliases.
template <Named E> constexpr std::optional<E> parse_name(std::string_view text) {
    for (const auto & [v, name] : kNames<E>)
        if (name == text) return v;
    return {};
}

}  // namespace cex
