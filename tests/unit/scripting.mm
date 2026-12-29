#include "check.hpp"

#include "scripting/command.hpp"
#include "scripting/config.hpp"
#include "scripting/scripting.hpp"
#include "scripting/typescript.hpp"

#include <algorithm>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <ranges>
#include <sys/socket.h>
#include <thread>

namespace cex {
namespace {

// A folder with a config, and its scripts.
struct Scripts {
    TempFolder               dir;
    std::vector<std::string> errors;
    Scripting                scripts{ { .folder = dir / "config", .trust_file = dir / "trust.json", .watch = true, .idle = 90s } };
    Subscription             print = scripts.failed.connect([this](const std::string & id, const Error & e) { errors.push_back(std::format("{}: {}", id, e.message)); });

    explicit Scripts(std::string_view config, std::string_view name = "cex.config.ts") { write(name, config); }
    void write(std::string_view name, std::string_view text) const {
        const auto path = std::format("{}/config/{}", dir.path, name);
        CHECK(make_folders(folder_of(path)));
        CHECK(write_file(path, text));
    }
    // The text after the transformation, or its error.
    std::string run(std::string_view chain, std::string_view text = "x", const ScriptContext & context = {}) {
        errors.clear();
        auto out = wait_for(scripts.transform(std::string(chain), std::string(text), context));
        return errors.empty() ? out : errors[0];
    }
    ScriptStatus status() { return wait_for(scripts.status()); }
    void         approve() { CHECK(scripts.approve(status().hash)); }
};
std::string error_of(const auto & result) { return result ? "no error" : result.error().message; }

// The part of the code that comes from the file.
std::string strip(std::string_view source, std::string_view file = "a.ts") {
    const auto js = to_javascript(file, source);
    if (!js) return js.error().message;
    const std::string_view code = js->code;
    return std::string(code.substr(code.find('\n') + 1, source.size()));
}

}  // namespace

// --- TypeScript ------------------------------------------------------------------------------------------------------

TEST("typescript: spaces replace the types") {
    struct Case {
        std::string_view source, code;
    };
    for (const auto & [source, code] : std::initializer_list<Case>{
             { "const a: string = 'x'", "const a         = 'x'" },
             { "function wrap<T>(x: T, opt?: number = 1): string { return x as string }", "function wrap   (x   , opt          = 1)         { return x           }" },
             { "const m = new Map<string, number>()", "const m = new Map                ()" },
             { "const ok = 1 < 2 && 3 > (0)", "const ok = 1 < 2 && 3 > (0)" },
             { "const t = `a ${s as string} : keep`", "const t = `a ${s          } : keep`" },
             { "const r = /a: string\\/[b]/gi, d = a / b / c", "const r = /a: string\\/[b]/gi, d = a / b / c" },
             { "// enum Fake { A }\n/* namespace B {} */\nconst s = \"x as string : number\"", "// enum Fake { A }\n/* namespace B {} */\nconst s = \"x as string : number\"" },
             { "interface A<T> { a: T }\nlet b = 1", ";                      \nlet b = 1" },
             { "type A = | 'x' | { b: () => void }\nlet b = 1", ";                                 \nlet b = 1" },
             { "const f = async <T,>(x: T): Promise<T> => x", "const f = async     (x   )             => x" },
             { "const v = x! + y!.z satisfies number", "const v = x  + y .z                 " },
             { "class A<T> extends B<T> implements C { private readonly x?: T; declare y: T; get z(): T { return this.x! } }",
               "class A    extends B                 {                  x    ; ;             get z()    { return this.x  } }" },
             { "const c = a ? (b) : (d) => e", "const c = a ? (b) : (d) => e" },
             { "abstract class A { abstract b(): void; c() {} }", "         class A { ;                   c() {} }" },
             { "function f(this: Window, a: string): a is 'b' { return a === 'b' }\n", "function f(              a        )           { return a === 'b' }\n" },
             { "function f(a: number): void;\nfunction f(a) {}", ";                           \nfunction f(a) {}" },
             { "let x = <const T,>(a: T) => a", "let x =           (a   ) => a" },
             { "for (const [k, v] of Object.entries(o) as [string, number][]) {}", "for (const [k, v] of Object.entries(o)                      ) {}" },
             { "const x = a < b, y = c > d", "const x = a < b, y = c > d" },
             { "const x = a < b, y = c > (d)", "const x = a < b, y = c > (d)" },
             { "let a = f<string>(b), c = f<string>`x`", "let a = f        (b), c = f        `x`" },
             { "declare module 'a'\nlet b = { c: 1 }", ";                 \nlet b = { c: 1 }" },
             { "declare global\n{ let a: 1 }\nlet b = 1", ";             \n            \nlet b = 1" },
             { "import 'a'; declare module", ";           ;             " },  // At the end of the file, this was an endless loop.
         })
        CHECK_EQ(strip(source), code);
    CHECK_EQ(strip("const a = b < c > (d)", "a.js"), "const a = b < c > (d)");  // JavaScript has no types.
}
TEST("typescript: errors have a position") {
    const std::pair<std::string_view, std::string_view> cases[] = {
        { "const a = 1\nenum Color { Red }\n", "SyntaxError: a.ts:2:1: TypeScript enums are not supported" },
        { "export const enum Dir { Up }\n", "SyntaxError: a.ts:1:14: TypeScript enums are not supported" },
        { "namespace Foo { export const x = 1 }\n", "SyntaxError: a.ts:1:1: TypeScript namespaces are not supported" },
        { "import fs = require('fs')\n", "SyntaxError: a.ts:1:8: import = require() is not supported" },
        { "class A { constructor(private a: string) {} }", "SyntaxError: a.ts:1:23: TypeScript parameter properties are not supported" },
    };
    for (const auto & [source, error] : cases) CHECK_EQ(strip(source), error);
    for (const std::string_view bad : { "export type { A } from 123", "export type * from 123" }) CHECK(strip(bad).ends_with(": expected module specifier string"));
    CHECK_EQ(strip("export type *;\n"), "SyntaxError: a.ts:1:14: expected 'from' in export type *");
    CHECK_EQ(strip("import a './b'"), "SyntaxError: a.ts:1:10: expected 'from' in import statement");
    CHECK(strip(std::string(100'000, '(')).contains("too many brackets"));
    CHECK(!strip("let a: " + std::string(100'000, '[')).empty());  // No deep recursion.
}
TEST("typescript: imports and the network") {
    const auto js = to_javascript("a.ts", R"js(import type { A } from "@cex/commands"
import { defineCexConfig, type B, openUrl as go } from "@cex/commands"
import helper from "./lib"
import * as all from './lib'
export { x } from "./other"
// fetch(1)
)js");
    CHECK(js && js->imports == std::vector<std::string>{ "@cex/commands", "./lib", "./other" });
    CHECK(js && !js->fetch);
    CHECK(js && js->code.contains("openUrl: go"));
    CHECK(to_javascript("a.ts", "export default { t: () => fetch('http://a.test') }")->fetch);
    CHECK(!to_javascript("a.ts", "/* fetch() */ const s = 'fetch()'")->fetch);
}
TEST("typescript: the types of another file leave no import, and the lines stay") {
    constexpr std::string_view source = R"js(export type { Foo, Bar as Baz } from "./types";
export type { Single } from './single'
export type {
  MultiA,
  MultiB,
} from
  "./multi";
export type * from "./all"
export type * as ns from "./ns";
export type { Local }
export type Alias = string | number
export { type OnlyType, keepVal } from "./mixed"
const after = 1
)js";
    const auto js = to_javascript("a.ts", source);
    CHECK(js && js->imports == std::vector<std::string>{ "./mixed" });
    CHECK(js && js->code.contains("get keepVal() { return ") && !js->code.contains("OnlyType") && !js->code.contains("ns()") && !js->code.contains("Local"));
    CHECK_EQ(join(split(strip(source), '\n') | std::views::transform([](auto line) { return trim(line); }), "|"), ";|;|;|||||;|;|;|;|;|const after = 1|");
}
TEST("typescript: a module gives all its names") {
    Scripts s(R"js(import { a, c, d, rest, x, y, tail, q, r, u, m, n, u1, u2, u3, asi, g, ag } from "./lib"
import { again, default as number } from "./lib"
import * as all from "./lib"
export default {
  transformations: {
    check: {
      name: "Check",
      transform: async () => {
        const gs = Array.from(g(3)).join("-")
        const agv = (await ag(5).next()).value
        return [a, c, d, rest.e + rest.f, x, y, tail.join("+"), q, r, u, m, n, u1.z, u2, u3, asi, gs, agv].join("|")
      },
    },
    more: { name: "More", transform: () => [again, number, all.count, all.add(), all.count, Object.keys(all).includes("hidden")].join("|") },
  },
})js");
    s.write("lib.ts", R"js(const o = { a: 1, b: 2, e: 5, f: 6 }
const k = "dyn"
const nested = { p: { q: 7 }, dyn: 8, "s-t": 9 }
export const { a, b: c, d = 4, ...rest } = o
export const [x, , y = 20, ...tail]: number[] = [10, 11, 12, 13]
export const { p: { q }, [k]: r, "s-t": u } = nested
export const m = 1, n: number = 2
export let u1: Record<string, number> = { z: 3 }, u2 = "a, b", u3 = [1, 2].join(",")
export const asi = 42
const hidden = 99
export function* g(v: number): Generator<number> { yield v; yield v + 1 }
export async function* ag(v: number) { yield v * 10 }
export { a as again }
export default 5 as number
export let count = 0
export const add = () => ++count
)js");
    CHECK_EQ(s.run("check"), "1|2|4|11|10|12|13|7|8|9|1|2|3|a, b|1,2|42|3-4|50");
    CHECK_EQ(s.run("more"), "1|5|0|1|1|false");
}

// --- The config --------------------------------------------------------------------------------------------------------

TEST("config: the folder") {
    const auto cex = environment("CEX_CONFIG_DIR"), hex = environment("HEX_CONFIG_DIR");
    const auto put = [](const char * name, std::string_view value) { value.empty() ? ::unsetenv(name) : ::setenv(name, std::string(value).c_str(), 1); };
    const std::tuple<const char *, const char *, const char *> cases[] = { { " /a b ", "/c", "/a b" }, { "", "/c\n", "/c" }, { "  ", "/c", "/c" }, { "/a", "", "/a" } };
    for (const auto & [ours, theirs, want] : cases) put("CEX_CONFIG_DIR", ours), put("HEX_CONFIG_DIR", theirs), CHECK_EQ(script_folder(), want);
    put("CEX_CONFIG_DIR", ""), put("HEX_CONFIG_DIR", "");
    CHECK(script_folder().ends_with("/.config/cex") || script_folder().ends_with("/.config/hex"));
    put("CEX_CONFIG_DIR", cex), put("HEX_CONFIG_DIR", hex);
}
TEST("config: files, names, and errors") {
    const Scripts s("import { f } from './lib'\nimport d from \"./data.json\"\nexport default { f, d }", "hex.config.ts");
    const auto    folder = s.dir / "config";
    CHECK(error_of(read_config(folder)).contains("Error: hex.config.ts: module not found: ./lib"));
    s.write("lib.ts", "import { exec } from 'node:child_process'\nimport './deep/er.js'\nexport const f = (s: string): string => s.trim()");
    s.write("deep/er.js", "import * as root from '../hex.config.ts'");  // A circle.
    s.write("data.json", R"js({"a": 1})js");
    const auto config = read_config(folder);
    CHECK_EQ(error_of(config), "no error");
    std::vector<std::string> names;
    for (const auto & file : config->files) names.push_back(file.name);
    CHECK_EQ(join(names, " "), "hex.config.ts lib.ts data.json deep/er.js");
    CHECK_EQ(config->files[1].imports, R"js({"node:child_process":"child_process","./deep/er.js":"deep/er.js"})js");
    CHECK(config->exec && !config->fetch && config->hash.size() == 64);

    s.write("data.json", R"js({"a": 1} )js");
    CHECK(read_config(folder)->hash != config->hash);  // The approval ends with each change.

    const std::pair<std::string_view, std::string_view> cases[] = {
        { "import fs from 'node:fs'", "Error: hex.config.ts: import not allowed: node:fs" },
        { "import x from '/etc/passwd'", "import not allowed" },
        { "import x from '../secret'", "Error: hex.config.ts: import escapes config folder: ../secret" },
        { "import x from './deep/../../secret'", "import escapes config folder" },
        { "import x from './deep'", "is a folder" },
        { "const a = '\xff'", "Error: hex.config.ts is not valid UTF-8" },
        { "enum A {}", "SyntaxError: hex.config.ts:1:1: TypeScript enums are not supported" },
    };
    for (const auto & [text, error] : cases) {
        s.write("hex.config.ts", text);
        CHECK(error_of(read_config(folder)).contains(error));
    }
    s.write("hex.config.ts", "import './data.json'");
    s.write("data.json", "{ a: 1 }");
    CHECK_EQ(error_of(read_config(folder)), "SyntaxError: data.json: invalid JSON");
    s.write("hex.config.ts", std::string((512 << 10) + 1, ' '));
    CHECK(error_of(read_config(folder)).contains("larger than 524288 bytes"));
    s.write("cex.config.js", "export default {}");
    CHECK(error_of(read_config(folder)).starts_with("Error: both cex.config.js and hex.config.ts exist in "));
    CHECK(read_config(s.dir / "nothing")->files.empty());

    for (int i = 0; i < 40; ++i) s.write(std::format("n{}.ts", i), std::format("import './n{}'", i + 1));
    s.write("cex.config.js", "import './n0'"), remove_file(folder + "/hex.config.ts");
    CHECK_EQ(error_of(read_config(folder)), "Error: config imports exceed 32 modules");
}

// --- Transformations -----------------------------------------------------------------------------------------------------

TEST("transform: built-in transformations and the space before the text") {
    TempFolder dir;
    Scripting  scripts({ .folder = dir / "none", .trust_file = dir / "trust.json" });
    struct Case {
        std::string_view chain, in, out;
    };
    for (const auto & [chain, in, out] : std::initializer_list<Case>{
             { "lowercase", "Hello WORLD! É", "hello world! é" },
             { "spongebob-case", "Hello, world! 123", "hElLo, WoRlD! 123" },
             { "no-trailing-punctuation", "Hello world.", "Hello world" },
             { "no-trailing-punctuation", "Hello world.,:   ", "Hello world   " },
             { "no-trailing-punctuation", "Wait...", "Wait..." },
             { "no-trailing-punctuation", "Really?", "Really?" },
             { "no-trailing-punctuation", "こんにちは。", "こんにちは" },
             { "no-trailing-punctuation", "你好， ", "你好 " },
             { "no-trailing-punctuation", ".", "" },
             { "lowercase, no-trailing-punctuation", " Then This.", " then this" },
             { "none", " A.", " A." },
             { "off", "A.", "A." },
             { "", "A.", "A." },
             { "lowercase", "", "" },
         })
        CHECK_EQ(wait_for(scripts.transform(std::string(chain), std::string(in), {})), out);

    std::string failed;
    const auto  s = scripts.failed.connect([&](const std::string & id, const Error & e) { failed = id + ": " + e.message; });
    CHECK_EQ(wait_for(scripts.transform("lowercase,mine,spongebob-case", "ABC", {})), "aBc");  // The other steps still run.
    CHECK(failed.starts_with("mine: Error: ") && failed.ends_with("has no cex.config.ts"));
    CHECK(wait_for(scripts.status()).entry.empty());
}
TEST("transform: functions of the config") {
    Scripts s(R"js(import { defineCexConfig, type HandlerContext } from "@cex/commands"
let runs = 0
export default defineCexConfig({
  transformations: {
    tag: { name: "Tag app", transform: (t: string, ctx: HandlerContext) => `[${ctx.application ?? "none"}:${ctx.source}] ${t.trim()}` },
    upper: { name: "Upper", transform: async (t: string) => t.toUpperCase() },
    probe: { name: "Probe", transform: () => [typeof process, typeof require, typeof module, typeof exports, typeof native, "windowTitle" in arguments].join("|") },
    context: { name: "Context", transform: (_, context) => JSON.stringify(context) },
    count: { name: "Count", transform: () => String(++runs) },
    nothing: { name: "Nothing", transform: () => "" },
    list: { name: "List", transform: () => ["a"] },
    bad: { name: "Bad", transform: () => {
      throw new TypeError("no é")
    } },
    deep: { name: "Deep", transform: (t: string) => JSON.parse(t).x },
    huge: { name: "Huge", transform: () => "x".repeat(70000) },
    half: { name: "Half", transform: () => "\ud83d a\u0000b" },
    "file:id": { name: "ID", transform: (t: string) => t + "!" },
  },
}))js");
    CHECK_EQ(s.run("tag", "  hello world  ", { .application = "Slack" }), " [Slack:dictation] hello world");
    CHECK_EQ(s.run("tag", "hello"), "[none:dictation] hello");
    CHECK_EQ(s.run("upper", "hello 你好"), "HELLO 你好");
    CHECK_EQ(s.run("file:id, upper", "a"), "A!");
    CHECK_EQ(s.run("context", "x", { .application = "com.a", .browser_host = "b.test", .browser_url = "https://b.test/\"", .window_title = "" }),
             R"js({"source":"dictation","application":"com.a","browserHost":"b.test","browserUrl":"https://b.test/\""})js");
    CHECK_EQ(s.run("nothing", " a"), "");
    CHECK_EQ(s.run("count"), "1");
    CHECK_EQ(s.run("count"), "2");  // The same context.
    CHECK_EQ(s.run("list"), "list: Error: Transformation list did not return a string");
    CHECK_EQ(s.run("bad"), "bad: TypeError: cex.config.ts:13:26: no é");
    CHECK(s.run("deep", "{").starts_with("deep: SyntaxError: "));
    CHECK_EQ(s.run("huge"), "huge: Error: script output (70000 bytes) exceeded 65536-byte buffer");
    CHECK(valid_utf8(s.run("half")));
    CHECK_EQ(s.run("missing"), "missing: Error: Unknown transformation: missing");
    CHECK_EQ(s.run("toString"), "toString: Error: Unknown transformation: toString");
    const auto status = s.status();
    CHECK_EQ(status.entry, "cex.config.ts");
    CHECK(status.generation == 1 && status.transformations.size() == 12 && status.transformations[0].name == "Tag app" && status.error.empty() && !status.fetch && !status.exec);
}
TEST("transform: a script does not see the host") {
    Scripts s(R"js(export default { transformations: {
      names: { name: "N", transform: () => ["process", "require", "module", "exports", "native", "waiting", "receive"].filter((n) => (0, eval)("typeof " + n) !== "undefined").join() + "." },
      escape: { name: "E", transform: async () => { try { await import("./cex.config.ts"); return "loaded" } catch (e) { return "refused" } } },
    } })js");
    CHECK_EQ(s.run("names"), ".");
    CHECK_EQ(s.run("escape"), "refused");
}
TEST("transform: a config that is not correct") {
    const std::pair<std::string_view, std::string_view> cases[] = {
        { "export default { transformations: { lowercase: { name: 'L', transform: t => t } } }", "conflicts with built-in: lowercase" },
        { "export default { transformations: { a: { name: 'A' } } }", "transformations.a.transform must be a function" },
        { "export default { transformations: { a: { name: 'A', timeout: 0, transform: t => t } } }", "timeout must be whole milliseconds from 1 to 60000" },
        { "export default { commands: { a: { phrases: [], run: () => {} } } }", "commands.a.phrases must be a non-empty array" },
        { "export default { commands: { a: { phrases: ['x'] } } }", "commands.a requires action or run" },
        { "export default 5", "default export must be a Cex config object" },
        { "export const a = 1", "default export must be a Cex config object" },
        { "export default { a: ,, }", "SyntaxError: cex.config.ts:1:" },
        { "\n\nmissing()\nexport default {}", "ReferenceError: cex.config.ts:3:" },
        { "throw 'text'", "Error: text" },
        { "", "default export must be a Cex config object" },
    };
    for (const auto & [text, error] : cases) {
        Scripts    s(text);
        const auto status = s.status();
        CHECK(status.entry.empty() && status.generation == 0);
        if (!CHECK(status.error.contains(error))) std::println("    {}", status.error);
    }
}

// --- Commands ----------------------------------------------------------------------------------------------------------------

TEST("commands: phrases, captures, and actions") {
    Scripts s(R"js(import { defineHexConfig, openUrl, openPath, press, typeText, digit, letter, choice, text, union } from "@hex/commands"
export default defineHexConfig({
  commands: {
    search: { phrases: ["search for {query}"], captures: { query: text() }, run: ({ captures }) => openUrl("https://example.com/?q=" + encodeURIComponent(captures.query)) },
    tab: { phrases: ["tab {n}"], when: { browserHost: "example.com" }, captures: { n: digit({ min: 1, max: 9 }) },
      run: async ({ hex, captures }) => { await hex.press({ key: String(captures.n), modifiers: ["command"], repeat: 2 }) } },
    pick: { phrases: ["pick {ch} {mode}"], captures: { ch: letter(), mode: choice({ fast: ["quick", "very fast"], slow: ["slow"] }) }, run: ({ captures }) => typeText(captures.ch + ":" + captures.mode) },
    any: { phrases: ["go {what}"], captures: { what: union(digit(), letter()) }, run: ({ cex, captures, context }) => { cex.openPath("/" + captures.what + context.source); return [press("a"), typeText("")] } },
    all: { phrases: ["open it"], action: openPath("/all") },
    here: { phrases: ["open it"], when: { application: "slack" }, action: openPath("/slack") },
    badUrl: { phrases: ["bad link"], run: () => openUrl("javascript:alert(1)") },
    silent: { phrases: ["Be, quiet!"], run: () => {} },
  },
}))js");
    const auto match = [&](std::string_view phrase, const ScriptContext & context = {}) -> std::string {
        const auto m = wait_for(s.scripts.match_command(std::string(phrase), context));
        if (!m) return m.error().message;
        std::string out = m->command;
        for (const auto & a : m->actions) out += std::format(" {}({}{}{})", name_of(a.kind), a.value, a.modifiers.empty() ? "" : "+" + join(a.modifiers, "+"), a.repeat > 1 ? std::format("*{}", a.repeat) : "");
        return out;
    };
    CHECK_EQ(match("Search for wool socks."), "search openUrl(https://example.com/?q=wool%20socks)");
    CHECK_EQ(match("search for"), "");
    CHECK_EQ(match("tab three", { .browser_host = "other.org" }), "");
    CHECK_EQ(match("tab three", { .browser_host = "docs.example.com" }), "tab press(3+command*2)");
    CHECK_EQ(match("tab zero", { .browser_host = "docs.example.com" }), "");
    CHECK_EQ(match("pick bravo quick"), "pick typeText(b:fast)");
    CHECK_EQ(match("pick c very fast"), "pick typeText(c:fast)");
    CHECK_EQ(match("pick c very"), "");
    CHECK_EQ(match("Go zulu!"), "any openPath(/zdictation) press(a) typeText()");
    CHECK_EQ(match("go 7"), "any openPath(/7dictation) press(a) typeText()");
    CHECK_EQ(match("open it"), "all openPath(/all)");
    CHECK_EQ(match("Open it", { .application = "com.tinyspeck.slackmacgap" }), "here openPath(/slack)");  // The command for this app wins.
    CHECK_EQ(match("bad link"), "Error: openUrl rejects javascript:, data:, and file: URLs");
    CHECK_EQ(match("be quiet"), "silent");
    CHECK_EQ(match(""), "");
    CHECK_EQ(s.status().commands.size(), 8u);

    Scripts none("export default {}");
    CHECK(wait_for(none.scripts.match_command("open it", {}))->command.empty());
}

// --- Time limits ---------------------------------------------------------------------------------------------------------------

TEST("time limits: a script cannot stop the app") {
    Scripts s(R"js(export default { transformations: {
      never: { name: "Never", timeout: 80, transform: () => new Promise(() => {}) },
      loop: { name: "Loop", timeout: 80, transform: () => { while (true) {} } },
      promises: { name: "Promises", timeout: 80, transform: async () => { for (;;) await null } },
      late: { name: "Late", timeout: 80, transform: (t) => { setTimeout(() => { for (;;); }, 1); return new Promise((done) => setTimeout(done, 5, t)) } },
      ok: { name: "Ok", transform: (t) => t + "!" },
    } })js");
    for (const std::string id : { "never", "loop", "promises" }) {
        const auto begin = Clock::now();
        CHECK_EQ(s.run(id), id + ": Error: timed out after 80 ms");
        CHECK(ms_since(begin) < 1000);
        CHECK_EQ(s.run("ok", "still"), "still!");
    }
    CHECK_EQ(s.run("late"), "late: Error: timed out after 80 ms");
    CHECK_EQ(s.run("never,ok"), "never: Error: timed out after 80 ms");
    CHECK_EQ(s.status().generation, 1);

    Scripts config("while (true) {}");
    CHECK_EQ(config.status().error, "Error: config load timed out after 2000 ms");
}
TEST("time limits: the end of the app does not wait") {
    std::optional<std::string> text;
    {
        Scripts s("export default { transformations: { a: { name: 'A', timeout: 60000, transform: () => { setTimeout(() => {}, 50000); return new Promise(() => {}) } } } }");
        start([](Scripts & scripts, std::optional<std::string> & out) -> Task<> { out = co_await scripts.scripts.transform("a", " the text", {}); }(s, text));
        CHECK(s.status().generation == 1 && !text);
    }
    CHECK(run_until([&] { return text.has_value(); }));
    CHECK_EQ(*text, " the text");
}
TEST("time limits: JavaScriptCore ends when nobody uses it") {
    const TempFolder dir;
    CHECK(write_file(dir / "cex.config.js", "let n = 0\nexport default { transformations: { count: { name: 'C', transform: () => String(++n) } } }"));
    Scripting scripts({ .folder = dir.path, .trust_file = dir / "trust.json", .watch = false, .idle = 0s });
    CHECK_EQ(wait_for(scripts.transform("count", "x", {})), "1");
    run_until([] { return false; }, 0.05);
    CHECK_EQ(wait_for(scripts.transform("count", "x", {})), "1");
}

// --- The functions of host.js -------------------------------------------------------------------------------------------------------

TEST("host: abort signals and timers") {
    Scripts s(R"js(export default { transformations: {
      basics: { name: "Basics", transform: () => {
        const c = new AbortController(), s = c.signal
        if (s.aborted !== false || s.reason !== undefined || s.onabort !== null) return "bad-init"
        s.throwIfAborted()
        const seen = []
        const removed = () => seen.push("removed"), kept = (e) => seen.push("kept:" + e.type + ":" + (e.target === s))
        s.onabort = (e) => seen.push("onabort:" + e.type)
        s.addEventListener("abort", removed)
        s.removeEventListener("abort", removed)
        s.addEventListener("abort", kept)
        s.addEventListener("abort", kept)
        s.addEventListener("abort", () => seen.push("once"), { once: true })
        s.addEventListener("abort", { handleEvent(e) { seen.push("obj:" + e.type) } })
        c.abort()
        const reason = s.reason
        c.abort("second")
        s.addEventListener("abort", () => seen.push("late"))
        if (!s.aborted || reason.name !== "AbortError" || s.reason !== reason) return "bad-abort"
        try { s.throwIfAborted(); return "bad-throw" } catch (e) { if (e !== reason) return "bad-throw" }
        if (AbortSignal.abort().reason.name !== "AbortError" || AbortSignal.abort("pre").reason !== "pre") return "bad-static"
        try { new AbortSignal(); return "bad-constructor" } catch (e) { if (!(e instanceof TypeError)) return "bad-constructor" }
        try { AbortSignal.timeout(-1); return "bad-timeout" } catch (e) { if (!(e instanceof TypeError)) return "bad-timeout" }
        return seen.join()
      } },
      timeout: { name: "Timeout", transform: () => new Promise((resolve) => {
        const s = AbortSignal.timeout(30)
        s.addEventListener("abort", () => resolve(s.aborted + ":" + s.reason.name), { once: true })
      }) },
      timers: { name: "Timers", transform: () => new Promise((resolve) => {
        let text = false, cancelled = false
        try { setTimeout("1 + 1", 1) } catch (e) { text = e instanceof TypeError }
        clearTimeout(setTimeout(() => { cancelled = true }, 10))
        clearTimeout(undefined)
        setTimeout((a, b) => resolve(`${text}:${cancelled}:${a}:${b}`), 35, "hi", 42)
      }) },
      many: { name: "Many", transform: () => { for (let i = 0; i < 100; ++i) setTimeout(() => {}, 1000); return "" } },
    } })js");
    CHECK_EQ(s.run("basics"), "onabort:abort,kept:abort:true,once,obj:abort");
    CHECK_EQ(s.run("timeout"), "true:TimeoutError");
    CHECK_EQ(s.run("timers"), "true:false:hi:42");
    CHECK_EQ(s.run("many"), "many: Error: Too many active timers (max 64)");
    CHECK(!s.status().fetch);
}
TEST("host: the user approves exactly this text") {
    constexpr std::string_view kConfig = R"js(import { execFile } from "node:child_process"
import { promisify } from "node:util"
const run = promisify(execFile)
export default { transformations: {
  echo: { name: "Echo", timeout: 5000, transform: async (t: string) => (await run("/bin/echo", [t])).stdout.trim() },
  net: { name: "Net", transform: async () => { await fetch("https://example.invalid/"); return "ok" } },
} })js";
    Scripts    s(kConfig);
    const auto before = s.status();
    CHECK(before.exec && before.fetch && !before.approved && before.hash.size() == 64);
    CHECK(s.run("echo", "secret").contains("node:child_process needs approval for this config (hash " + before.hash));
    CHECK(s.run("net").contains("fetch needs approval for this config"));
    s.approve();
    CHECK_EQ(s.run("echo", "approved $HOME; ls"), "approved $HOME; ls");
    s.write("cex.config.ts", std::string(kConfig) + "// edited\n");
    CHECK(run_until([&] { return s.status().hash != before.hash; }));
    CHECK(!s.status().approved);
    CHECK(s.run("echo", "nope").contains("needs approval"));
}
TEST("host: a config that needs its approval to load") {
    Scripts s("await_(fetch('http://127.0.0.1:1/'))\nfunction await_(p: Promise<unknown>) { p.catch(() => {}) }\nexport default { transformations: { a: { name: 'A', transform: () => 'a' } } }");
    CHECK(s.status().error.empty());  // The error is in the promise.
    Scripts program("import { exec } from 'child_process'\nimport { promisify } from 'util'\npromisify(exec)('true')\nexport default 1");
    CHECK(program.status().exec && !program.status().hash.empty());
}
TEST("host: programs") {
    Scripts s(R"js(import { exec, execFile } from "node:child_process"
import { promisify } from "node:util"
const run = promisify(execFile), shell = promisify(exec)
const t = (transform) => ({ name: "T", timeout: 10000, transform })
export default { transformations: {
  big: t(async () => {
    const r = await run("/usr/bin/perl", ["-e", 'print "A" x 262144; print STDERR "B" x 131072;'], { timeout: 5000 })
    return `${r.stdout.length}:${r.stderr.length}:${r.stdout[0]}:${r.stdout[262143]}`
  }),
  capped: t(async () => String((await run("/usr/bin/perl", ["-e", 'print "Z" x 262144;'], { timeout: 5000, maxBuffer: 4096 })).stdout.length)),
  pipeIn: t(async () => {
    const payload = "Q".repeat(131072)
    const r = await run("/bin/cat", [], { input: payload, timeout: 5000 })
    return `${r.stdout.length}:${r.stdout === payload}`
  }),
  stubborn: t(async () => {
    try {
      await run("/usr/bin/perl", ["-e", '$SIG{TERM}="IGNORE"; $|=1; print "ready\\n"; while (1) { select(undef,undef,undef,0.05); }'], { timeout: 150 })
      return "unexpected-ok"
    } catch (e) {
      return `killed=${e.killed}:${e.code}:${e.message}:out=${e.stdout.trim()}`
    }
  }),
  flood: t(async () => { try { await run("/usr/bin/yes", [], { timeout: 150 }) } catch (e) { return [e.killed, e.code, e.stdout.length].join("|") } }),
  code: t(async () => { try { await shell("echo out; echo err >&2; exit 3") } catch (e) { return [e.message, e.code, e.killed, e.stdout.trim(), e.stderr.trim()].join("|") } }),
  missing: t(async () => { try { await run("/no/such/program") } catch (e) { return e.message } }),
  name: t(async () => (await run("echo", ["found in PATH"])).stdout.trim()),
  env: t(async () => (await shell("echo $A $B; pwd; env | wc -l", { env: { A: 1, B: "two words", PATH: "/bin:/usr/bin" }, cwd: "/usr/bin" })).stdout.trim().replace(/\s+/g, " ")),
  callback: t(() => new Promise((done) => execFile("/bin/echo", ["a", "b"], (error, stdout) => done(`${error}:${stdout.trim()}`)))),
  kill: t(() => new Promise((done) => { const child = exec("sleep 5", () => done("reply")); setTimeout(() => { child.kill(); done("killed:" + child.killed) }, 20) })),
  leave: t(() => { exec("sleep 5; echo late"); return "gone" }),
  orphan: t(async () => (await shell("(sleep 3; echo late) & echo now")).stdout.trim()),
} })js");
    s.approve();
    CHECK_EQ(s.run("big"), "262144:131072:A:A");
    CHECK_EQ(s.run("capped"), "4096");
    CHECK_EQ(s.run("pipeIn"), "131072:true");
    const auto begin = Clock::now();
    CHECK_EQ(s.run("stubborn"), "killed=true:9:Command timed out after 150 ms:out=ready");
    CHECK_EQ(s.run("flood"), "true|15|1048576");  // It writes without a pause, but its time limit ends it.
    CHECK(ms_since(begin) < 1500);
    CHECK_EQ(s.run("code"), "Command exited with code 3|3|false|out|err");
    CHECK_EQ(s.run("missing"), "cannot start /no/such/program: No such file or directory");
    CHECK_EQ(s.run("name"), "found in PATH");
    CHECK(s.run("env").starts_with("1 two words /usr/bin "));
    CHECK_EQ(s.run("callback"), "null:a b");
    CHECK_EQ(s.run("kill"), "killed:true");
    CHECK_EQ(s.run("orphan"), "now");
    CHECK_EQ(s.run("leave"), "gone");  // The end of the test stops the program.
}
TEST("host: fetch") {
    // Answers "/ok" with the request, and waits on "/slow".
    const Fd    server(::socket(AF_INET, SOCK_STREAM, 0));
    sockaddr_in address{ .sin_len = sizeof(sockaddr_in), .sin_family = AF_INET, .sin_port = 0, .sin_addr = { htonl(INADDR_LOOPBACK) }, .sin_zero = {} };
    socklen_t   size = sizeof address;
    CHECK(::bind(server.fd, reinterpret_cast<sockaddr *>(&address), size) == 0 && ::listen(server.fd, 8) == 0 && ::getsockname(server.fd, reinterpret_cast<sockaddr *>(&address), &size) == 0);
    std::vector<Fd> open;
    std::jthread    thread([&] {
        for (;;) {
            Fd client(::accept(server.fd, nullptr, nullptr));
            if (!client) return;
            const int on = 1;
            ::setsockopt(client.fd, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof on);
            std::string request;
            char        part[4096];
            while (!request.contains("\r\n\r\n") || (request.contains("/ok") && !request.ends_with("}"))) {
                const ssize_t n = ::read(client.fd, part, sizeof part);
                if (n <= 0) break;
                request.append(part, static_cast<size_t>(n));
            }
            if (request.contains(" /quit ")) return;
            if (request.contains(" /slow ")) {
                open.push_back(std::move(client));
                continue;
            }
            const auto body  = request.contains(" /big ") ? std::string(5 << 20, 'x') : request.substr(0, request.find(' ')) + "|" + request.substr(request.find("\r\n\r\n") + 4) + (request.contains("X-Test: 1") ? "|header" : "");
            const auto reply = std::format("HTTP/1.1 {} OK\r\nContent-Type: text/plain\r\nX-Reply: Yes\r\nContent-Length: {}\r\nConnection: close\r\n\r\n{}", request.contains("/bad") ? 404 : 200, body.size(), body);
            for (size_t at = 0; at < reply.size();) {
                const ssize_t n = ::write(client.fd, reply.data() + at, reply.size() - at);
                if (n <= 0) break;
                at += static_cast<size_t>(n);
            }
        }
    });
    const auto base = std::format("http://127.0.0.1:{}", ntohs(address.sin_port));
    Scripts    s(std::format("const BASE = '{}'\n", base) + R"js(const t = (transform) => ({ name: "T", timeout: 5000, transform })
const error = async (f) => { try { await f(); return "none" } catch (e) { return e?.name ?? String(e) } }
export default { transformations: {
  before: t(async () => {
    const c = new AbortController()
    c.abort()
    return [await error(() => fetch(BASE + "/ok", { signal: c.signal })), await error(() => fetch(BASE + "/ok", { signal: AbortSignal.abort("stop-now") })), await error(() => fetch(BASE + "/ok", { signal: "invalid" }))].join(":")
  }),
  ok: t(async (text) => {
    const c = new AbortController(), timer = setTimeout(() => c.abort(), 5000)
    try {
      const r = await fetch(BASE + "/ok", { method: "POST", headers: { "Content-Type": "application/json", "X-Test": 1 }, body: JSON.stringify({ text }), signal: c.signal })
      return [r.ok, r.status, r.headers.get("x-reply"), r.headers.has("nope"), await r.text(), r.bodyUsed].join(" ")
    } finally { clearTimeout(timer) }
  }),
  missing: t(async () => { const r = await fetch(new String(BASE + "/bad")); return `${r.ok} ${r.status}` }),
  slow: t(async () => { const c = new AbortController(); setTimeout(() => c.abort(), 60); return error(() => fetch(BASE + "/slow", { signal: c.signal })) }),
  big: t(async () => { try { await fetch(BASE + "/big") } catch (e) { return e.message } }),
  file: t(async () => { try { await fetch("file:///etc/passwd") } catch (e) { return e.message } }),
  refused: t(() => error(() => fetch("http://127.0.0.1:1/"))),
} })js");
    CHECK_EQ(s.run("before"), "AbortError:stop-now:TypeError");
    CHECK(s.run("ok").contains("fetch needs approval"));
    s.approve();
    CHECK_EQ(s.run("ok", "hi"), R"js(true 200 Yes false POST|{"text":"hi"}|header true)js");
    CHECK_EQ(s.run("missing"), "false 404");
    const auto begin = Clock::now();
    CHECK_EQ(s.run("slow"), "AbortError");
    CHECK(ms_since(begin) < 500);
    CHECK_EQ(s.run("big"), "fetch response exceeded 4 MiB limit");
    CHECK_EQ(s.run("file"), "fetch only supports http and https URLs");
    CHECK_EQ(s.run("refused"), "TypeError");
    ::shutdown(server.fd, SHUT_RDWR);
    const Fd quit(::socket(AF_INET, SOCK_STREAM, 0));
    if (::connect(quit.fd, reinterpret_cast<const sockaddr *>(&address), sizeof address) == 0) (void)::write(quit.fd, "GET /quit \r\n\r\n", 14);
}

// --- Changes of the files --------------------------------------------------------------------------------------------------------------

TEST("watch: a change of a file starts the config again") {
    Scripts    s("import { mark } from './lib/mark'\nexport default { transformations: { a: { name: 'A', transform: (t: string) => t + mark } } }");
    const auto becomes = [&](std::string_view text) { return run_until([&] { return s.run("a") == text; }, 5); };
    CHECK(s.run("a").contains("module not found: ./lib/mark"));
    s.write("lib/mark.ts", "export const mark: string = '1'");
    CHECK(becomes("x1"));
    s.write("lib/mark.ts", "export const mark: string = '2'");
    CHECK(becomes("x2"));
    CHECK_EQ(s.status().generation, 2);

    s.write("lib/mark.ts", "export const mark: = '3'");  // The last good config stays.
    CHECK(run_until([&] { return !s.status().error.empty(); }));
    CHECK_EQ(s.run("a"), "x2");
    CHECK_EQ(s.status().generation, 2);
    s.write("lib/mark.ts", "export const mark: string = '2'");
    CHECK(run_until([&] { return s.status().error.empty(); }));

    remove_file(s.dir / "config/cex.config.ts");
    CHECK(run_until([&] { return s.status().entry.empty(); }));
    CHECK(s.run("a").contains("has no cex.config.ts"));
    s.write("cex.config.ts", "export default { transformations: { a: { name: 'A', transform: () => 'new' } } }");
    CHECK_EQ(s.run("a"), "new");  // Without a config, each use looks again.
}
TEST("watch: the config can be a link") {
    const TempFolder real;
    CHECK(write_file(real / "dotfiles/cex.config.ts", "") || make_folders(real / "dotfiles"));
    CHECK(write_file(real / "dotfiles/mine.ts", "export default { transformations: { a: { name: 'A', transform: () => '1' } } }"));
    Scripts s("", "note.txt");
    CHECK(::symlink((real / "dotfiles/mine.ts").c_str(), (s.dir / "config/cex.config.ts").c_str()) == 0);
    CHECK_EQ(s.run("a"), "1");
    CHECK(write_file(real / "dotfiles/mine.ts", "export default { transformations: { a: { name: 'A', transform: () => '2' } } }"));
    CHECK(run_until([&] { return s.run("a") == "2"; }));
}

// --- The command line -------------------------------------------------------------------------------------------------------------------

TEST("command line: init, status, list, approve, and test") {
    const TempFolder dir;
    ::setenv("CEX_HOME", dir.path.c_str(), 1);
    const auto folder = dir / "config";
    int        code   = 0;
    const auto run    = [&](std::initializer_list<std::string_view> words) {
        std::vector<std::string_view> args = words;
        args.insert(args.end(), { "--dir", folder });
        const CommandResult r = script_command(args);
        code = r.code;
        CHECK(code != 2 || (r.out.empty() && !r.err.empty()));
        return replace_all(r.out + r.err, folder, "DIR");
    };
    CHECK_EQ(run({}), "state: notConfigured\ndir: DIR\ntransformations: 0 custom, 3 built-in\ncommands: 0\n");
    CHECK_EQ(code, 0);
    CHECK_EQ(run({ "init" }), "initialized DIR/cex.config.ts\n");
    CHECK(file_exists(folder + "/cex.d.ts") && file_exists(folder + "/tsconfig.json"));
    CHECK_EQ(run({ "status" }), "state: active\ndir: DIR\nconfig: cex.config.ts (gen 1)\ntransformations: 1 custom, 3 built-in\ncommands: 0\n");
    CHECK_EQ(run({ "test", "trim-whitespace", "  a b  " }), " a b\n");
    CHECK_EQ(run({ "test", "nope", "a" }), "a\n[cex:script] transform 'nope' failed: Error: Unknown transformation: nope\n");
    CHECK_EQ(run({ "approve" }), "config does not request fetch or node:child_process\n");

    CHECK(write_file(folder + "/cex.config.ts", R"js(import { press, exec } from "@cex/commands"
export default { commands: { go: { phrases: ["go now", "go {n}"], when: { browserHost: "example.com" }, run: () => press({ key: "g", modifiers: ["command", "shift"] }) } },
  transformations: { net: { name: "Net", transform: () => fetch("https://a.invalid") } } })js"));
    CHECK_EQ(run({ "init" }), "kept existing config in DIR\n");
    CHECK_EQ(run({ "list" }), "Transformations:\n  lowercase (built-in) - Lowercase\n  spongebob-case (built-in) - SpongeBob case\n  no-trailing-punctuation (built-in) - No final period\n"
                              "  net (custom) - Net\nCommands:\n  go: go now | go {n}\n");
    CHECK_EQ(run({ "test", "--command", "Go now.", "--url", "https://www.docs.example.com/a" }), "matched: go\n  action: press(key=g, mods=[command,shift], repeat=1)\n");
    CHECK_EQ(run({ "test", "--command", "go now" }), "matched: false\n");
    const auto hash = read_config(folder)->hash;
    CHECK(run({ "status" }).ends_with(std::format("commands: 1\npermissions: needs approval (fetch=true, exec=false, hash={})\n", hash)));
    CHECK_EQ(run({ "approve" }), std::format("approved {} -> {}/transform-trust.json\n", hash, dir.path));
    CHECK_EQ(read_file(dir / "transform-trust.json").value_or(""), std::format("{{\"approved\":\"{}\"}}\n", hash));
    CHECK(run({ "status" }).contains("permissions: approved ("));

    CHECK_EQ(run({ "test", "--command" }), "usage: cex --commands test --command PHRASE [--app APP] [--url URL] [--dir DIR]\n");
    CHECK_EQ(code, 2);
    CHECK_EQ(run({ "test", "lowercase" }), "usage: cex --commands test TRANSFORM_ID TEXT [--app APP] [--url URL] [--dir DIR]\n");
    CHECK_EQ(run({ "nope" }), "error: unknown --commands subcommand 'nope' (expected status|list|test|init|approve)\n");
    CHECK(write_file(folder + "/cex.config.ts", "export default {"));
    CHECK_EQ(run({ "status" }), "state: error\ndir: DIR\ntransformations: 0 custom, 3 built-in\ncommands: 0\nerror: SyntaxError: cex.config.ts:2:1: Unexpected token ')'\n");
    CHECK_EQ(code, 1);
}

}  // namespace cex
