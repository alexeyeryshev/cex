#include "list.hpp"

#include "../base/clock.hpp"
#include "../base/text.hpp"

#include <ctime>
#include <ranges>

namespace cex {
namespace {

using Kind = PickItem::Kind;

std::string seconds(int64_t ms) { return std::format("{}.{} s", (ms + 50) / 1000, (ms + 50) / 100 % 10); }
std::string length(int64_t ms) { return ms <= 0 ? "" : ms < 60'000 ? seconds(ms) : duration_label(ms + 500); }

std::string_view day_of(int64_t ms, int64_t now) {
    const auto day = [](int64_t t) {
        const time_t s = t / 1000;
        tm           local{};
        ::localtime_r(&s, &local);
        return (s + local.tm_gmtoff) / 86'400;
    };
    const auto ago = day(now) - day(ms);
    return ago <= 0 ? "Today" : ago == 1 ? "Yesterday" : "Earlier";
}

bool in_scope(PickScope scope, Kind kind) {
    switch (scope) {
        case PickScope::all: return true;
        case PickScope::dictations: return kind == Kind::dictation;
        case PickScope::shots: return kind == Kind::screenshot || kind == Kind::sound;
        case PickScope::videos: return kind == Kind::video;
        case PickScope::annotations: return kind == Kind::annotation;
    }
    return false;
}

bool is_terminal(std::string_view app) {
    constexpr std::string_view kTerminals[] = { "com.apple.terminal", "com.googlecode.iterm2", "com.mitchellh.ghostty", "net.kovidgoyal.kitty",
                                                "io.alacritty",       "org.wezfurlong.wezterm", "dev.warp.warp-stable", "co.zeit.hyper" };
    return std::ranges::contains(kTerminals, lower_ascii(app));
}

}  // namespace

PickItem PickItem::dictation(const Entry & e, std::string app) {
    std::vector<std::string> facts;
    if (e.audio_ms) facts.push_back(length(e.audio_ms) + " audio");
    if (e.asr_ms) facts.push_back("Latency " + (e.asr_ms < 1000 ? std::format("{} ms", e.asr_ms) : seconds(e.asr_ms)));
    const std::string_view raw = trim(e.raw).empty() || trim(e.raw) == trim(e.text) ? "" : e.raw;
    return { .at_ms = e.created_ms, .text = std::string(e.text), .raw = std::string(raw), .app = std::move(app), .facts = join(facts, " · "), .path = {} };
}
PickItem PickItem::file(const std::string & path, std::string size, int64_t at_ms) {
    const std::string type  = extension(path);
    const bool        sound = std::ranges::contains(std::to_array<std::string_view>({ "wav", "m4a", "mp3", "ogg", "flac" }), type);
    return { .kind = type == "mp4" || type == "mov" ? Kind::video : sound ? Kind::sound : Kind::screenshot, .at_ms = at_ms, .text = {}, .raw = {}, .app = {}, .facts = std::move(size), .path = path };
}
PickItem PickItem::annotation(const std::string & folder, std::string words, std::string destination, int64_t duration_ms, int64_t at_ms) {
    return { .kind = Kind::annotation, .at_ms = at_ms, .text = std::move(words), .raw = {}, .app = std::move(destination), .facts = length(duration_ms), .path = folder };
}
std::string PickItem::title() const {
    std::string out = join(split_words(text), " ");
    if (out.empty() && kind == Kind::annotation) out = app;
    if (out.empty()) out = file_name(path);
    return out.empty() ? std::string(name_of(kind)) : out;
}
std::string PickItem::picture() const {
    return kind == Kind::screenshot || kind == Kind::video ? path : kind == Kind::annotation ? path + "/contact-sheet.png" : "";
}

PickList::PickList(std::vector<PickItem> items, int64_t now) {
    std::ranges::stable_sort(items, std::greater{}, &PickItem::at_ms);
    for (PickItem & i : items) {
        PickRow row{ .item = {}, .title = i.title(), .age = age(i.at_ms, now), .day = day_of(i.at_ms, now), .words = {} };
        if (trim(i.text).empty()) i.app.clear();  // The title of an annotation without words is its destination.
        row.words = lower(std::format("{}\n{}\n{}\n{}\n{}", row.title, i.text, i.raw, i.app, row.age));
        row.item  = std::move(i);
        all.push_back(std::move(row));
    }
    filter();
}
void PickList::filter(bool keep_selection) {
    const PickRow *   before = keep_selection ? row() : nullptr;
    const std::string needle = lower(query);
    const auto        words  = split_words(needle);
    shown.clear();
    for (const PickRow & r : all)
        if (in_scope(scope, r.item.kind) && std::ranges::all_of(words, [&](std::string_view w) { return r.words.contains(w); })) shown.push_back(&r);
    const auto at = std::ranges::find(shown, before);
    selected      = at == shown.end() ? 0 : static_cast<size_t>(at - shown.begin());
}
std::vector<PickScope> PickList::scopes() const {
    std::vector<PickScope> out;
    for (const auto & [scope_, name] : kNames<PickScope>)
        if (scope_ <= PickScope::dictations || std::ranges::any_of(all, [&](const PickRow & r) { return in_scope(scope_, r.item.kind); })) out.push_back(scope_);
    return out;
}
std::string PickList::count() const {
    if (!query.empty() || scope != PickScope::all) return std::format("{} of {}", shown.size(), all.size());
    return all.size() == 1 ? "1 item" : std::format("{} items", all.size());
}

PickContent content_of(const PickItem & item, std::string_view app) {
    if (item.kind == Kind::dictation) return { .file = {}, .text = item.text };
    if (item.kind != Kind::annotation) return { .file = item.path, .text = {} };
    PickContent out{ .file = item.picture(), .text = item.text };
    if (!file_exists(out.file)) out.file.clear();
    if (auto summary = read_file(item.path + "/summary.md", 1 << 20); summary && !trim(*summary).empty() && valid_utf8(*summary)) out.text = std::move(*summary);
    if (out.file.empty() || !is_terminal(app)) return out;
    if (!out.text.contains(out.file)) out.text = trim(out.text).empty() ? out.file : std::format("{}\n{}", out.file, out.text);
    out.file.clear();
    return out;
}

}  // namespace cex
