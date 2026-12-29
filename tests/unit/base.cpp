#include "base/async.hpp"
#include "base/clock.hpp"
#include "base/fields.hpp"
#include "base/signal.hpp"
#include "check.hpp"

#include <thread>

namespace cex {

namespace {
Task<int> answer() {
    co_await background();
    CHECK(!is_main_thread());
    co_return 42;
}
Task<> steps(SerialQueue & queue, bool & done) {
    CHECK_EQ(co_await answer(), 42);
    CHECK(!is_main_thread());
    co_await main_thread();
    CHECK(is_main_thread());
    co_await on(queue);
    CHECK(!is_main_thread());
    co_await sleep(5ms);
    CHECK(is_main_thread());
    done = true;
}
struct Inner {
    int  n = 0;
    bool operator==(const Inner &) const = default;
};
struct Outer {
    std::string              name = "default";
    std::vector<Inner>       list;
    std::optional<double>    real;
    bool                     on = false;
    int                      small = 1;
};
}  // namespace
template <> inline constexpr auto kFields<Inner> = std::tuple{ Field{ "n", &Inner::n } };
template <> inline constexpr auto kFields<Outer> =
    std::tuple{ Field{ "name", &Outer::name }, Field{ "list", &Outer::list }, Field{ "real", &Outer::real }, Field{ "on", &Outer::on },
                Field{ "small", &Outer::small, +[](const int & v) { return v < 10; } } };

TEST("coroutines, queues, and timers") {
    bool        done = false;
    int         ticks = 0;
    SerialQueue queue("test");
    Timer       t;
    t = Timer(1ms, [&] {
        if (++ticks == 3) t.stop();
    });
    start(steps(queue, done));
    CHECK(run_until([&] { return done && ticks == 3; }));
    CHECK(!t);
}
TEST("a value that arrives later") {
    std::string got;
    const auto  wait = [&](const Later<int> & value, char name, Fn<void()> then = [] {}) {
        start([](Later<int> v, char n, std::string & to, Fn<void()> f) -> Task<> {
            to += std::format("{}{} ", n, co_await v);
            f();
        }(value, name, got, std::move(then)));
    };
    const Later<int> now;
    now.set(1), now.set(2);  // The first value counts.
    wait(now, 'a');
    CHECK_EQ(got, "a1 ");
    auto later = std::make_unique<Later<int>>();
    wait(*later, 'b', [&] { later.reset(); });  // The object that has the value can end before the next one continues.
    wait(*later, 'c');
    later->set(3);
    CHECK_EQ(got, "a1 b3 c3 ");
    const Later<int> sent;
    wait(sent, 'd');
    std::thread([sent] { sent.send(4); }).join();
    CHECK(!got.contains('d') && run_until([&] { return got.ends_with("d4 "); }));
}
TEST("signals and functions") {
    Signal<int> s;
    int         sum = 0;
    {
        const auto a = s.connect([&](int v) { sum += v; });
        s(2);
    }
    s(3);
    CHECK_EQ(sum, 2);
    auto         p = std::make_unique<int>(7);
    Fn<int(int)> f = [p = std::move(p)](int x) { return *p + x; }, g = std::move(f);
    CHECK(g(1) == 8 && !f);
}
TEST("json") {
    for (const char * s : { "{}", "[]", " [1, -2.5e3, true, false, null] ", R"({"a":{"b":["c"]}})", "\"\"", "0" }) CHECK(json::parse(s));
    for (const char * s : { "", "{", "[1,]", "{\"a\"}", "{\"a\":}", "[1 2]", "\"abc", R"("\x")", R"("\ud800")", R"("\udc00")", "tru", "+1", ".5", "1x", "[]]", "nul", R"("\u12)", R"({"a":1,})" }) CHECK(!json::parse(s));
    CHECK(!json::parse(std::string(200, '[') + std::string(200, ']')));
    for (const char * s : { R"({"a":1,"a":2})", R"([{"b":{"a":1,"\u0061":2}}])", "\"a\nb\"", "\"a\x01\"" }) CHECK(json::parse(s) && !json::parse_strict(s));
    CHECK(json::parse_strict(R"({"a":{"a":"\n"},"b":[{"a":1},{"a":2}]})"));
    const auto v = json::parse(R"({"t":"a\"\\\/\n\t\u00e9\ud83d\ude00","n":1766900000123,"big":1e300,"s":"x"})");
    CHECK(v && v->str("t") == "a\"\\/\n\t\u00e9\U0001F600");
    CHECK(v && v->num("n") == 1766900000123 && v->num("big") == 0 && v->num("s") == 0 && v->num("none") == 0 && v->str("n").empty());
    const std::string odd  = "q\" b\\ nl\n tab\t nul\x01 \u00e9";
    const auto        back = json::parse(json::quote(odd));
    CHECK(back && *back->string() == odd);
    json::Writer w;
    w.open()("a", 3)("b", "x\"y")("c", true)("d", 0.5).open("e", '[').item(1).item("z").close().close();
    CHECK_EQ(w.text(), R"({"a":3,"b":"x\"y","c":true,"d":0.5,"e":[1,"z"]})");
    CHECK_EQ(json::print(*json::parse(w.text())), w.text());
}
TEST("described structs") {
    const Outer o{ .name = "x", .list = { { 1 }, { 2 } }, .real = 0.5, .on = true };
    CHECK_EQ(to_json(o), R"({"name":"x","list":[{"n":1},{"n":2}],"real":0.5,"on":true,"small":1})");
    const auto back = from_json<Outer>(to_json(o));
    CHECK(back && back->name == "x" && back->list == o.list && back->real == 0.5 && back->on);
    const auto damaged = from_json<Outer>(R"({"name":5,"list":[{"n":"a"},7,{"n":3}],"real":null,"small":99})");
    CHECK(damaged && damaged->name == "default" && damaged->list.size() == 2 && !damaged->real && damaged->small == 1);
}
TEST("text") {
    CHECK_EQ(fold("Hello, WORLD-wide 42!"), " hello world wide 42 ");
    CHECK_EQ(fold("Café ÜBER naïve"), " cafe uber naive ");
    CHECK(fold("").empty() && fold(" .,! ").empty());
    CHECK_EQ(fold("\xff\xfe" "abc"), " abc ");  // Not valid UTF-8.
    CHECK(count_words("  a  b\tc\n") == 3 && count_words("") == 0 && count_words(" ") == 0);
    CHECK_EQ(lower("ÀB"), "àb");
    CHECK_EQ(one_line("  a  b \n c ", 3), "a b…");
    CHECK_EQ(join(split("a,b,,c", ','), "|"), "a|b||c");
    CHECK_EQ(cut("aé", 2), "a");
    CHECK(valid_utf8("é") && !valid_utf8("\xff") && repair_utf8("a\xff") == "a\uFFFD");
    CHECK(parse_number<int>("12") == 12 && !parse_number<int>("12x") && !parse_number<int>(""));
}
TEST("emoji in the search text") {
    const std::pair<std::string_view, std::string_view> cases[] = {
        { "hello 🥹", " hello 🥹 " }, { "hello🥹🥹world", " hello 🥹🥹 world " }, { "🫠", " 🫠 " },  // Newer than Unicode 6.1.
        { "hello 😀 world", " hello world " }, { "😀", "" }, { "Привет, ☕ мир", " привет мир " },
    };
    for (const auto & [text, folded] : cases) CHECK_EQ(fold(text), folded);
}
TEST("numbers that a person types") {
    const std::pair<std::string_view, std::optional<int>> whole[] = { { "5", 5 }, { "+5", 5 }, { "-5", -5 }, { "0005", 5 }, { " 5", {} }, { "+ 5", {} }, { "+-5", {} }, { "++5", {} }, { "+", {} }, { "", {} }, { "5x", {} }, { "5.0", {} }, { "99999999999", {} } };
    for (const auto & [text, value] : whole) CHECK(parse_typed<int>(text) == value);
    const std::pair<std::string_view, std::optional<double>> real[] = { { "28.9", 28.9 }, { "-0.5", -0.5 }, { ".5", 0.5 }, { "7", 7 }, { "1e3", {} }, { "+1", {} }, { "0x1", {} }, { "inf", {} }, { "nan", {} }, { " 1", {} }, { "1.2.3", {} }, { "-", {} }, { "", {} } };
    for (const auto & [text, value] : real) CHECK(parse_decimal(text) == value);
}
TEST("time") {
    CHECK_EQ(duration_label(18'400), "0:18");
    CHECK_EQ(duration_label(3'723'000), "1:02:03");
    CHECK_EQ(age(1000, 1000 + 4 * 60'000), "4m ago");
}
TEST("the size of a file") {
    const std::pair<int64_t, std::string_view> sizes[] = { { 0, "0 B" }, { 1, "1 B" }, { 1023, "1023 B" }, { 1024, "1 KB" }, { 1500, "1 KB" }, { 1536, "2 KB" }, { 2560, "3 KB" }, { 1'048'575, "1024 KB" }, { 1'048'576, "1.0 MB" },
                                                           { 1'101'005, "1.1 MB" }, { 1'310'720, "1.3 MB" }, { 1'572'864, "1.5 MB" }, { 2'097'151, "2.0 MB" }, { 1'073'741'824, "1.0 GB" }, { 2'684'354'560, "2.5 GB" }, { -1, "0 B" } };
    for (const auto & [bytes, label] : sizes) CHECK_EQ(file_size_label(bytes), label);
    CHECK_EQ(file_size_label(std::numeric_limits<int64_t>::max()), "8589934592.0 GB");
}
TEST("files") {
    const TempFolder dir;
    CHECK(write_file(dir / "x.txt", "hello"));
    CHECK_EQ(read_file(dir / "x.txt").value(), "hello");
    CHECK(!read_file(dir / "none") && !read_file(dir / "x.txt", 2));
    CHECK(make_folders(dir / "a/b") && file_info(dir / "a/b")->folder && list_folder(dir.path).size() == 2);
    CHECK(folder_of("/a/b") == "/a" && file_name("/a/b/") == "b" && extension("x.TAR.Gz") == "gz" && folder_of("/a") == "/");
    CHECK_EQ(sha256("abc"), "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    CHECK(remove_tree(dir / "a") && !file_exists(dir / "a"));
}

}  // namespace cex
