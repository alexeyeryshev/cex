// A small test runner. `make test-NAME ONLY="part of a name"` runs some tests.
//
//     namespace cex {
//     TEST("folds diacritics") { CHECK(fold("Café") == " cafe "); }
//     }
//
// Write the tests inside `namespace cex`: macOS has global types with names such as `Rect`, `Style`, and `Point`.
// A test that needs files uses `const TempFolder dir;`. A test with coroutines or timers uses `run_until`.
#pragma once
#include "base/files.hpp"

#include <CoreFoundation/CoreFoundation.h>
#include <print>
#include <random>
#include <source_location>
#include <unistd.h>

namespace check {

struct Test {
    std::string_view name;
    void (*run)();
};
inline std::vector<Test> & tests() {
    static std::vector<Test> all;
    return all;
}
inline int checks = 0, failures = 0;
struct Add {
    Add(std::string_view name, void (*run)()) { tests().push_back({ name, run }); }
};
inline bool that(bool ok, std::string_view what, std::source_location at = std::source_location::current()) {
    ++checks;
    if (!ok && ++failures <= 30) std::println("{}:{}: {}", at.file_name(), at.line(), what);
    return ok;
}
template <class A, class B> bool equal(const A & a, const B & b, std::string_view what, std::source_location at = std::source_location::current()) {
    if (that(a == b, what, at)) return true;
    if constexpr (requires { std::format("{}{}", a, b); })
        if (failures <= 30) std::println("    left:  {}\n    right: {}", a, b);
    return false;
}

// The same numbers in each run.
inline std::mt19937 & rng() {
    static std::mt19937 r(7);
    return r;
}
inline float uniform(float lo, float hi) { return std::uniform_real_distribution<float>(lo, hi)(rng()); }

// A new folder that the destructor deletes.
struct TempFolder {
    std::string path;
    TempFolder() {
        char name[] = "/tmp/cex-test-XXXXXX";
        path        = ::mkdtemp(name) ? name : "/tmp/cex-test";
    }
    ~TempFolder() { (void) cex::remove_tree(path); }
    std::string operator/(std::string_view name) const { return std::format("{}/{}", path, name); }
};

// Runs the main loop until the condition is true. Returns false after the time limit.
template <class F> bool run_until(F && done, double seconds = 5) {
    const CFAbsoluteTime end = CFAbsoluteTimeGetCurrent() + seconds;
    while (!done()) {
        if (CFAbsoluteTimeGetCurrent() > end) return false;
        CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.002, true);
    }
    return true;
}

}  // namespace check
namespace cex {
using check::rng, check::uniform, check::TempFolder, check::run_until;
}

#define CHECK_JOIN2(a, b) a##b
#define CHECK_JOIN(a, b) CHECK_JOIN2(a, b)
#define TEST(name)                                                                            \
    static void               CHECK_JOIN(test_, __LINE__)();                                  \
    static const ::check::Add CHECK_JOIN(add_, __LINE__)(name, &CHECK_JOIN(test_, __LINE__)); \
    static void               CHECK_JOIN(test_, __LINE__)()
#define CHECK(...) ::check::that(static_cast<bool>(__VA_ARGS__), #__VA_ARGS__)
#define CHECK_EQ(a, ...) ::check::equal(a, __VA_ARGS__, #a " == " #__VA_ARGS__)

#ifndef CHECK_NO_MAIN
int main(int argc, char ** argv) {
    ::alarm(120);  // A test that hangs must fail.
    for (const auto & t : check::tests()) {
        if (argc > 1 && !t.name.contains(argv[1])) continue;
        const int before = check::failures;
        t.run();
        if (check::failures != before) std::println("FAILED: {}", t.name);
    }
    std::println("{}: {} tests, {} checks, {} failures", cex::file_name(argv[0]), check::tests().size(), check::checks, check::failures);
    return check::failures ? 1 : 0;
}
#endif
