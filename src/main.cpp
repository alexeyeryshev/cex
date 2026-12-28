// Command line of Cex, a C++ port of Hex. `cex app` runs the menu-bar app.
#include "engine_loader.hpp"
#include "history.hpp"
#include "json.hpp"
#include "paths.hpp"

#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <memory>
#include <span>

namespace {

using namespace cex;
using Args = std::span<char *>;

constexpr const char * kVersion = "0.1.0";
constexpr const char * kHelp    = R"(Cex, a C++ port of Hex: local voice dictation

Usage:
  cex transcribe FILE [--model PATH] [--json]   Transcribe an audio file and print the text
  cex history [--search QUERY] [--limit N] [--json]
                                                Search dictations; each word matches as a prefix
  cex import-hex [DIR]                          Copy history.json from Hex (read-only for Hex)
  cex app [--no-hotkey]                         Run the menu-bar app: hold Left Option to dictate
  cex --version | --help
)";

void put(int fd, std::string_view s) {
    while (!s.empty()) {
        const ssize_t n = ::write(fd, s.data(), s.size());
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return;
        s.remove_prefix(static_cast<size_t>(n));
    }
}
int fail(std::string_view message, int code = 1) {
    put(2, std::format("cex: {}\n", message));
    return code;
}

// Reads the value of an option such as `--limit 5`. Returns false if the value is missing.
bool take(Args a, size_t & i, const char *& out) { return i + 1 < a.size() ? (out = a[++i], true) : false; }

int transcribe(Args a) {
    const char * file = nullptr, * model = nullptr;
    bool         json = false;
    for (size_t i = 0; i < a.size(); ++i) {
        const std::string_view s = a[i];
        if (s == "--json") json = true;
        else if (s == "--model") { if (!take(a, i, model)) return fail("--model needs a path", 2); }
        else if (s.starts_with("--") || file) return fail(std::format("unexpected argument {}", s), 2);
        else file = a[i];
    }
    if (!file) return fail("transcribe needs an audio file", 2);
    std::string       error;
    const EngineApi * api = EngineApi::load(error);
    if (!api) return fail(error);
    const std::string path = model ? model : model_path();
    const char *      text = nullptr;
    CexTimings        t{};
    char              message[512] = "";
    if (api->transcribe_file(path.c_str(), file, &text, &t, message, sizeof message)) return fail(message);
    put(1, json ? std::format("{{\"text\":{},\"audio_ms\":{:.0f},\"load_ms\":{:.1f},\"run_ms\":{:.1f},\"encode_ms\":{:.1f},\"decode_ms\":{:.1f}}}\n",
                              json::quote(text), t.audio_ms, t.load_ms, t.run_ms, t.encode_ms, t.decode_ms)
                : std::string(text) + "\n");
    return 0;
}

int history(Args a) {
    const char * query = "", * count = nullptr;
    size_t       limit = 25;
    bool         json  = false;
    for (size_t i = 0; i < a.size(); ++i) {
        const std::string_view s = a[i];
        if (s == "--json") json = true;
        else if (s == "--search") { if (!take(a, i, query)) return fail("--search needs a query", 2); }
        else if (s == "--limit") {
            if (!take(a, i, count)) return fail("--limit needs a number", 2);
            const auto r = std::from_chars(count, count + std::strlen(count), limit);
            if (r.ec != std::errc{} || *r.ptr || limit == 0) return fail("--limit needs a number of 1 or more", 2);
        } else return fail(std::format("unexpected argument {}", s), 2);
    }
    const auto h = History::open(history_path());
    if (!h) return fail(h.error());
    std::string out;
    if (json) out = "[";
    else std::format_to(std::back_inserter(out), "{} dictations, {} words\n", h->totals().entries, h->totals().words);
    h->search(query, limit, [&](const EntryView & e) {
        if (json) {
            std::format_to(std::back_inserter(out), "{}{{\"id\":{},\"created_ms\":{},\"app\":{},\"text\":{}}}", out.size() > 1 ? "," : "",
                           e.id, e.created_ms, json::quote(e.app), json::quote(e.text));
        } else {
            char         when[32];
            const time_t s = e.created_ms / 1000;
            tm           local{};
            ::localtime_r(&s, &local);
            std::strftime(when, sizeof when, "%F %T", &local);
            std::format_to(std::back_inserter(out), "#{} {} [{}] {}\n", e.id, when, e.app, e.text);
        }
    });
    if (json) out += "]\n";
    put(1, out);
    return 0;
}

int import_hex(Args a) {
    if (a.size() > 1) return fail("import-hex takes one directory", 2);
    const std::string from = (a.empty() ? support_dir("hex") : std::string(a[0])) + "/history.json";
    const std::string to   = history_path();
    if (const auto h = History::open(to); !h) return fail(h.error());
    else if (h->totals().entries) return fail(std::format("{} already has {} dictations; import only into an empty history", to, h->totals().entries));

    const std::unique_ptr<FILE, decltype(&std::fclose)> f(std::fopen(from.c_str(), "rb"), std::fclose);
    if (!f) return fail(std::format("cannot open {}: {}", from, std::strerror(errno)));
    std::string text;
    for (char buf[1 << 16]; const size_t n = std::fread(buf, 1, sizeof buf, f.get());) text.append(buf, n);
    const auto   root = json::Parser(text).parse();
    const auto * list = root ? root->find("entries") : nullptr;
    const auto * rows = list ? std::get_if<json::Array>(&list->v) : nullptr;
    if (!rows) return fail(from + " is not a Hex history file");

    std::vector<Entry> entries;
    for (const json::Value & r : *rows) {
        Entry e{ .id = r.num("id"), .created_ms = r.num("timestamp_ms"), .audio_ms = static_cast<uint32_t>(r.num("audio_ms")),
                 .asr_ms = static_cast<uint32_t>(r.num("inference_ms")), .raw = r.str("raw_text"), .text = r.str("final_text"),
                 .app = r.str("application"), .model = r.str("model") };
        if (e.text.empty()) continue;
        e.words = count_words(e.text);
        entries.push_back(std::move(e));
    }
    std::ranges::stable_sort(entries, {}, [](const Entry & e) { return std::pair(e.created_ms, e.id); });
    if (const auto ok = History::append(to, entries); !ok) return fail(ok.error());
    put(1, std::format("imported {} dictations into {}\n", entries.size(), to));
    return 0;
}

// The menu-bar app is a separate executable, so the command line does not load the graphics frameworks.
int open_app(Args a) {
    const std::string   path = executable_dir() + "/cex-app";
    std::vector<char *> argv{ const_cast<char *>(path.c_str()) };
    argv.insert(argv.end(), a.begin(), a.end());
    argv.push_back(nullptr);
    ::execv(path.c_str(), argv.data());
    return fail(std::format("cannot start {}: {}", path, std::strerror(errno)));
}

int run(Args a) {
    const std::string_view cmd  = a.empty() ? "--help" : a[0];
    const Args             rest = a.empty() ? a : a.subspan(1);
    if (cmd == "transcribe") return transcribe(rest);
    if (cmd == "history") return history(rest);
    if (cmd == "import-hex") return import_hex(rest);
    if (cmd == "app") return open_app(rest);
    if (cmd == "--version") return put(1, std::format("cex {}\n", kVersion)), 0;
    if (cmd == "--help" || cmd == "-h") return put(1, kHelp), 0;
    return put(2, kHelp), 2;
}

}  // namespace

int main(int argc, char ** argv) {
    // Exits without destructors: the kernel releases the model faster than an orderly teardown.
    ::_exit(run(Args(argv, static_cast<size_t>(argc)).subspan(argc ? 1 : 0)));
}
