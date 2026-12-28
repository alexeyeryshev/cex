#include "package.hpp"

namespace cex {
using namespace annotate;

constexpr bool positive(const int64_t & v) { return v >= 0; }
constexpr bool known_version(const uint32_t & v) { return v <= 1; }

template <> inline constexpr auto kFields<Frame> = std::tuple{
    Field{ "x", &Frame::x }, Field{ "y", &Frame::y }, Field{ "width", &Frame::width }, Field{ "height", &Frame::height }, Field{ "scale", &Frame::scale },
};
template <> inline constexpr auto kFields<Target> = std::tuple{
    Field{ "mode", &Target::mode }, Field{ "app", &Target::app }, Field{ "title", &Target::title }, Field{ "displayId", &Target::display_id }, Field{ "frame", &Target::frame },
    Field{ "url", &Target::url }, Field{ "bundleId", &Target::bundle_id },
};
template <> inline constexpr auto kFields<Words> = std::tuple{ Field{ "t0", &Words::t0, positive }, Field{ "t1", &Words::t1, positive }, Field{ "text", &Words::text } };
template <> inline constexpr auto kFields<Transcript> = std::tuple{
    Field{ "source", &Transcript::source }, Field{ "text", &Transcript::text }, Field{ "segments", &Transcript::segments }, Field{ "words", &Transcript::words },
    Sparse{ "estimated", &Transcript::estimated },
};
template <> inline constexpr auto kFields<Stroke> = std::tuple{
    Field{ "t0", &Stroke::t0, positive }, Field{ "t1", &Stroke::t1, positive }, Field{ "fw", &Stroke::fw }, Field{ "fh", &Stroke::fh }, Field{ "color", &Stroke::color },
    Field{ "width", &Stroke::width }, Field{ "tool", &Stroke::tool }, Field{ "pts", &Stroke::points },
};
template <> inline constexpr auto kFields<Mark> = std::tuple{
    Field{ "id", &Mark::id }, Field{ "strokes", &Mark::strokes }, Field{ "t0", &Mark::t0, positive }, Field{ "t1", &Mark::t1, positive }, Field{ "boxNorm", &Mark::box },
    Field{ "shape", &Mark::shape }, Field{ "description", &Mark::description }, Field{ "frame", &Mark::frame }, Field{ "label", &Mark::label },
};
template <> inline constexpr auto kFields<Event> = std::tuple{
    Field{ "t", &Event::t, positive }, Field{ "kind", &Event::kind }, Field{ "x", &Event::x }, Field{ "y", &Event::y }, Field{ "detail", &Event::detail },
    Sparse{ "rawJson", &Event::raw_json },
};
template <> inline constexpr auto kFields<Keyframe> = std::tuple{
    Field{ "index", &Keyframe::index }, Field{ "t", &Keyframe::t, positive }, Field{ "reason", &Keyframe::reason }, Field{ "file", &Keyframe::file },
    Sparse{ "cleanFile", &Keyframe::clean_file }, Field{ "event", &Keyframe::event }, Sparse{ "said", &Keyframe::said }, Field{ "markId", &Keyframe::mark_id },
};
template <> inline constexpr auto kFields<Destination> = std::tuple{
    Field{ "session", &Destination::session }, Field{ "title", &Destination::title }, Field{ "via", &Destination::via }, Field{ "sentAtMs", &Destination::sent_at_ms, positive },
    Field{ "server", &Destination::server },
};
template <> inline constexpr auto kFields<Annotation> = std::tuple{
    Field{ "version", &Annotation::version, known_version }, Field{ "id", &Annotation::id }, Field{ "createdAtMs", &Annotation::created_at_ms, positive },
    Field{ "durationMs", &Annotation::duration_ms, positive }, Field{ "target", &Annotation::target }, Sparse{ "transcript", &Annotation::transcript },
    Field{ "strokes", &Annotation::strokes }, Field{ "marks", &Annotation::marks }, Field{ "events", &Annotation::events }, Field{ "keyframes", &Annotation::keyframes },
    Field{ "contactSheet", &Annotation::contact_sheet }, Field{ "video", &Annotation::video }, Field{ "videoOffsetMs", &Annotation::video_offset_ms },
    Field{ "audio", &Annotation::audio }, Field{ "audioStoppedAtMs", &Annotation::audio_stopped_at_ms, positive }, Sparse{ "autocrop", &Annotation::autocrop },
    Field{ "cleanFrames", &Annotation::clean_frames }, Sparse{ "destination", &Annotation::destination }, Field{ "pinned", &Annotation::pinned },
};

namespace annotate {
namespace {

// "display_id" and "displayId" are the same member: old files use the first form.
std::string camel(std::string_view key) {
    std::string out;
    for (size_t i = 0; i < key.size(); ++i) out += key[i] == '_' && i + 1 < key.size() ? upper(key.substr(++i, 1)) : std::string(1, key[i]);
    return out;
}

// Reads JSON in place and stops at the first error. A tree of values is no option here: the file can have megabytes of pen
// points, and the members that Cex does not know must keep their text.
class Reader {
  public:
    explicit Reader(std::string_view text) : p_(text.data()), end_(p_ + text.size()) {}

    bool read(bool & v) { return word("true") ? v = true : word("false") ? (v = false, true) : false; }
    bool read(double & v) {
        const auto d = parse_double(number());
        return d && std::isfinite(*d) ? v = *d, true : false;
    }
    template <std::integral T> bool read(T & v) {
        const std::string_view text = number();
        if (const auto n = parse_number<T>(text)) return v = *n, true;
        const auto d = parse_double(text);  // Old files have the places of clicks with a fraction.
        if (!d || std::is_unsigned_v<T> || std::abs(*d) > 9e18) return false;
        return v = static_cast<T>(std::llround(*d)), true;
    }
    bool read(std::string & v) {
        const char * start = (space(), p_);
        if (!eat('"')) return false;
        for (; p_ < end_ && *p_ != '"'; ++p_) p_ += *p_ == '\\' && p_ + 1 < end_;
        if (!eat('"')) return false;
        auto text = json::parse({ start, p_ });
        return text ? v = std::move(std::get<std::string>(text->v)), true : false;
    }
    bool read(Box & v) {
        static constexpr std::array<std::string_view, 4> kNames{ "x0", "y0", "x1", "y1" };
        const std::array to{ &v.x0, &v.y0, &v.x1, &v.y1 };
        size_t           n = 0;
        if (space(), p_ < end_ && *p_ == '[') return items([&] { return n < 4 && read(*to[n++]); }) && n == 4;
        return members([&](std::string_view key) {  // The form of old files.
            const auto at = static_cast<size_t>(std::ranges::find(kNames, key) - kNames.begin());
            return at < 4 ? read(*to[at]) : skip();
        });
    }
    bool read(std::vector<Dot> & v) {
        std::array<int64_t, 3> xyt{};
        size_t                 n = 0;
        v.clear();
        return items([&] {
            if (!read(xyt[n++ % 3])) return false;
            if (n % 3) return true;
            const auto [x, y, dt] = xyt;
            v.push_back({ static_cast<int32_t>(x), static_cast<int32_t>(y), dt });
            return x >= 0 && x <= kScale && y >= 0 && y <= kScale;
        }) && n % 3 == 0;
    }
    template <class T> bool read(std::optional<T> & v) { return read(v.emplace()); }
    template <class T> bool read(std::vector<T> & v) {
        v.clear();
        if constexpr (std::same_as<T, std::string>)
            if (space(), p_ < end_ && *p_ == '"') return read(v.emplace_back());  // Old files have one name in place of a list.
        return items([&] { return read(v.emplace_back()); });
    }
    template <Described S> bool read(S & v) {
        return members([&](const std::string & key) {
            std::optional<bool> good;
            const std::string   name = camel(key);
            for_each_field<S>([&](const auto & f) {
                if (f.name == name) good = word("null") || (read(v.*f.member) && (!f.valid || f.valid(v.*f.member)));
            });
            return good ? *good : other(key, v);
        });
    }
    bool read(Unknown & v) {
        const char * start = (space(), p_);
        if (!skip()) return false;
        v.json.assign(start, p_);
        return json::parse(v.json).has_value();
    }

    // Calls `value(key)` for each member. It must read the value.
    template <class F> bool members(F && value) {
        if (!eat('{')) return false;
        if (eat('}')) return true;
        do {
            std::string key;
            if (!read(key) || !eat(':') || !value(key)) return false;
        } while (eat(','));
        return eat('}');
    }
    // Finds the end of a value.
    bool skip() {
        int depth = 0;
        do {
            space();
            if (p_ == end_) return false;
            if (std::string text; *p_ == '"') {
                if (!read(text)) return false;
            } else {
                depth += *p_ == '{' || *p_ == '[' ? 1 : *p_ == '}' || *p_ == ']' ? -1 : 0;
                for (++p_; p_ < end_ && !std::string_view("{}[]\",:").contains(*p_) && !is_space(*p_);) ++p_;
            }
            space();
            while (depth > 0 && p_ < end_ && (*p_ == ',' || *p_ == ':')) ++p_, space();
        } while (depth > 0);
        return depth == 0;
    }
    bool done() { return space(), p_ == end_; }

  private:
    // The members that are not in the tables.
    bool other(std::string_view, auto &) { return skip(); }
    bool other(std::string_view key, Annotation & a) { return read(a.extra.emplace_back(std::string(key), "")); }
    bool other(std::string_view key, Target & t) { return key == "windowTitle" ? read(t.title) : read(t.extra.emplace_back(std::string(key), "")); }
    bool other(std::string_view key, Event & e) {
        if (key == "raw") {
            Unknown raw;
            return read(raw) && (e.raw_json = std::move(raw.json), true);
        }
        if (key != "label" && key != "shortcut" && key != "app") return skip();
        std::string text;
        if (!word("null") && !read(text)) return false;
        if (e.detail.empty()) e.detail = std::move(text);
        return true;
    }

    template <class F> bool items(F && item) {
        if (!eat('[')) return false;
        if (eat(']')) return true;
        do
            if (!item()) return false;
        while (eat(','));
        return eat(']');
    }
    void space() {
        while (p_ < end_ && is_space(*p_)) ++p_;
    }
    bool eat(char c) { return space(), p_ < end_ && *p_ == c ? ++p_, true : false; }
    bool word(std::string_view w) { return space(), std::string_view(p_, end_).starts_with(w) ? p_ += w.size(), true : false; }
    std::string_view number() {
        space();
        const char * start = p_;
        while (p_ < end_ && (is_digit(*p_) || std::string_view("+-.eE").contains(*p_))) ++p_;
        return { start, p_ };
    }
    const char * p_, * end_;
};

template <class T> void write_known(json::Writer & w, const T & v) {
    using cex::to_json;
    w.open();
    for_each_field<T>([&](const auto & f) {
        if constexpr (requires { f.unset(v); })
            if (f.unset(v)) return;
        to_json(w.key(f.name), v.*f.member);
    });
    for (const Unknown & u : v.extra) w.raw(u.key, u.json);
    w.close();
}

}  // namespace

Result<Package> parse_package(std::string_view text) {
    if (text.size() > kMaxManifest) return fail("annotation manifest exceeds 64 MiB limit");
    if (!trim(text).starts_with('{')) return fail("annotation manifest must be a JSON object");
    Package          p{ .wrapped = false };
    std::string_view error = "malformed package JSON";
    Reader           scan(text), r(text);
    (void) scan.members([&](std::string_view key) { return p.wrapped = key == "formatVersion" || key == "annotation", !p.wrapped && scan.skip(); });
    if (!p.wrapped) {
        if (!r.read(p.annotation)) return fail("invalid annotation JSON");
    } else {
        bool       has_version = false, has_annotation = false;
        const bool good = r.members([&](const std::string & key) {
            if (key == "formatVersion") {
                uint32_t version = 0;
                has_version      = r.read(version);
                error            = has_version ? "unsupported annotation formatVersion" : "invalid formatVersion";
                return has_version && version == 1;
            }
            if (key == "annotation") return error = "invalid annotation payload", has_annotation = r.read(p.annotation);
            return error = "malformed package JSON", r.read(p.extra.emplace_back(key, ""));
        });
        if (!good) return fail("{}", error);
        if (!has_version || !has_annotation) return fail("missing {}", has_version ? "annotation" : "formatVersion");
    }
    if (!r.done()) return fail("unexpected trailing JSON data");
    return p;
}

std::string to_json(const Package & p) {
    json::Writer w;
    if (!p.wrapped) return to_json(w, p.annotation), w.text();
    w.open()("formatVersion", 1);
    to_json(w.key("annotation"), p.annotation);
    for (const Unknown & u : p.extra) w.raw(u.key, u.json);
    return w.close().text();
}
void to_json(json::Writer & w, const Annotation & a) { write_known(w, a); }
void to_json(json::Writer & w, const Target & t) { write_known(w, t); }
void to_json(json::Writer & w, const Box & b) { w.open('[').item(b.x0).item(b.y0).item(b.x1).item(b.y1).close(); }
void to_json(json::Writer & w, const std::vector<Dot> & points) {
    w.open('[');
    for (const Dot & d : points) w.item(d.x).item(d.y).item(d.dt);
    w.close();
}

std::string clock(int64_t ms) { return std::format("{}:{:02}", ms / 60'000, ms / 1000 % 60); }

}  // namespace annotate
}  // namespace cex
