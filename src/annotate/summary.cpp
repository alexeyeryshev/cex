#include "summary.hpp"

#include "../router/opencode.hpp"

namespace cex::annotate {
namespace {

// Puts a text on one line.
std::string flat(std::string_view text) {
    std::string out;
    for (size_t i = 0; i < text.size();) {
        const char32_t c = next_char(text, i);
        if (c < 32 || c == 127 || c == 0x85 || c == 0x2028 || c == 0x2029) out += ' ';
        else append(out, c);
    }
    return join(split_words(out), " ");
}

std::string header_text(std::string_view text, size_t max) {
    const std::string out = replace_all(replace_all(flat(text), "[", "\\["), "]", "\\]");
    if (count_chars(out) <= max) return out;
    size_t at = 0;
    for (size_t n = 1; n < max; ++n) (void) next_char(out, at);
    return std::format("{}…", trim(out.substr(0, at)));
}

// The words of the user. A line cannot start with "[": it could look like a header.
std::string spoken(std::string_view text) {
    std::vector<std::string> lines;
    for (const auto line : split(text, '\n'))
        if (std::string s = flat(line); !s.empty()) lines.push_back(s.starts_with('[') ? "\\" + s : s);
    return join(lines, " ");
}

std::string place(int64_t v) { return std::format("{}{}.{:02}", v < 0 ? "-" : "", std::abs(v) / kScale, std::abs(v) % kScale / 100); }
std::string area(const Box & b) {
    const auto at = [](double v) { return place(std::llround(v * kScale)); };
    return std::format("x {}–{}, y {}–{}", at(b.x0), at(b.x1), at(b.y0), at(b.y1));
}

std::string mark_text(const Mark & m) {
    const std::string box = area(m.box), many = m.strokes.size() > 1 ? std::format(" ({} strokes)", m.strokes.size()) : "", label = flat(m.label);
    std::string       text = flat(m.description);
    if (text.empty())
        text = m.shape == "circle"      ? std::format("circled region {}{}", box, many)
               : m.shape == "underline" ? std::format("underlined region {}{}", box, many)
               : m.shape == "line"      ? std::format("drew a line in {}", box)
               : m.shape == "arrow"     ? std::format("drew an arrow in {}", box)
               : m.shape == "rect" || m.shape == "box" ? std::format("boxed region {}{}", box, many)
               : m.shape == "flag"      ? "flagged this moment"
                                        : std::format("marked region {}{}", box, many);
    return label.empty() ? text : std::format("{} over “{}”", text, label);
}

std::string event_text(const Event & e) {
    const std::string detail = flat(e.detail), at = std::format("(x {}, y {})", place(e.x), place(e.y));
    const auto        text   = [&](std::string_view with, std::string_view without) { return detail.empty() ? std::string(without) : std::format("{} {}", with, detail); };
    if (e.kind == "app" || e.kind == "app_event") return text("app:", "app event");
    if (e.kind == "app_change") return text("switched to", "switched app");
    if (e.kind == "key") return text("pressed", "pressed a key");
    if (e.kind == "scroll") return text("scrolled", "scrolled");
    if (!detail.empty()) return detail;
    static constexpr std::pair<std::string_view, std::string_view> kVerbs[] = { { "click", "clicked" }, { "tap", "tapped" }, { "point", "pointed at" }, { "drag", "dragged" } };
    for (const auto & [kind, verb] : kVerbs)
        if (e.kind == kind) return std::format("{} {}", verb, at);
    return e.kind.empty() ? "event" : std::format("{} {}", e.kind, at);
}
// The events that say where the user was, not what the user did.
bool is_context(const Event & e) { return e.kind == "app" || e.kind == "context" || e.kind == "context_change" || e.kind.starts_with("app_"); }

std::string number_in_circle(size_t n) {
    std::string out;
    if (n <= 20) append(out, U'①' + static_cast<char32_t>(n - 1));
    return n <= 20 ? out : std::format("{}.", n);
}

}  // namespace

std::string summary(const Annotation & a, std::string_view folder) {
    std::string out;
    const auto  line = [&]<class... T>(std::format_string<T...> f, T &&... args) { std::format_to(std::back_inserter(out), f, std::forward<T>(args)...), out += '\n'; };

    const std::string app = header_text(a.target.app, 200), title = header_text(a.target.title, 200), target = app.empty() ? "Display" : app;
    line("[hex-annotate {} · {}{} · {}]", clock(a.duration_ms), target, title.empty() || title == target ? "" : std::format(" “{}”", title), folder);
    if (const auto & d = a.destination) {
        const std::string page = header_text(a.target.url, 512);
        line("For session: {} ({}){}", header_text(trim(d->title).empty() ? d->session : d->title, 200), d->session, page.empty() ? "" : " · page " + page);
    }
    if (!a.keyframes.empty()) line("Open {}frames/{}", a.contact_sheet.empty() ? "" : a.contact_sheet + " and ", router::kLookAtImages);
    if (a.audio_stopped_at_ms > 0) line("Audio stopped at {}; the rest of this capture has no audio.", duration_label(a.audio_stopped_at_ms));
    if (a.autocrop) line("Cropped to: {}", area(*a.autocrop));

    std::vector<Event> events = a.events;
    std::ranges::stable_sort(events, {}, &Event::t);
    const auto context = [&](int64_t from, int64_t to) {
        for (const Event & e : events)
            if (is_context(e) && e.t >= from && e.t < to) line("  · {} {}", clock(e.t), event_text(e));
    };
    if (a.keyframes.empty())
        for (const Event & e : events) line("· {} {}", clock(e.t), event_text(e));
    else context(0, a.keyframes[0].t);

    bool words = false;
    for (size_t i = 0; i < a.keyframes.size(); ++i) {
        const Keyframe &  k    = a.keyframes[i];
        const auto        mark = std::ranges::find_if(a.marks, [&](const Mark & m) { return !k.mark_id.empty() && m.id == k.mark_id; });
        const bool        flag = mark != a.marks.end() && mark->shape == "flag";
        const std::string said = spoken(k.said);
        std::string       head = flat(k.event);
        if (head.empty() && mark != a.marks.end()) head = mark_text(*mark);
        if (head.empty()) head = trim(k.reason).empty() ? "keyframe" : flat(k.reason);
        const std::string about = header_text(head.substr(0, head.find(" (")), 120);
        words                   = words || !said.empty();
        line("- #{} ({}){}{}", k.index, clock(k.t), flag ? " ⚑" : !said.empty() && k.reason == "click" && !about.empty() ? std::format(" [{}]", about) : "",
             said.empty() ? " " + head : std::format(" “{}”", said));

        std::vector<Mark> shown;
        std::ranges::copy_if(a.marks, std::back_inserter(shown), [&](const Mark & m) { return !m.strokes.empty() && k.shows(m); });
        std::ranges::stable_sort(shown, {}, &Mark::t0);
        if (shown.size() >= 2)
            for (size_t n = 0; n < shown.size(); ++n) line("  {} {}", number_in_circle(n + 1), mark_text(shown[n]));
        context(k.t, i + 1 < a.keyframes.size() ? a.keyframes[i + 1].t : INT64_MAX);
    }
    if (const std::string said = a.transcript && !words ? spoken(a.transcript->text) : ""; !said.empty()) line("“{}”", said);
    return out;
}

}  // namespace cex::annotate
