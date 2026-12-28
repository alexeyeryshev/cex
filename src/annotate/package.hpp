// The `.hexannotation` package: what the user said, drew, and clicked on the screen, for a coding agent. It is a folder:
//
//     annotation.json   summary.md   contact-sheet.png   frames/frame-01.png ...   recording.mp4   audio.wav
//
// This file has the types of `annotation.json` and its codec:
//
//     Result<Package> package = parse_package(text);
//     package->annotation.destination = { .session = "ses_1" };
//     std::string text = to_json(*package);      // Members that Cex does not know are still there, with the same text.
//
// All times are milliseconds from the start of the capture. All places on the screen are 0 ... kScale from the top left
// corner of the target, in both directions.
#pragma once
#include "../base/fields.hpp"

#include <algorithm>
#include <span>

namespace cex::annotate {

inline constexpr int32_t kScale       = 10'000;
inline constexpr size_t  kMaxManifest = 64 << 20;

// A member that Cex does not know, and its JSON text.
struct Unknown {
    std::string key, json;
    bool operator==(const Unknown &) const = default;
};

struct Frame {
    double x = 0, y = 0, width = 0, height = 0, scale = 1;
    bool operator==(const Frame &) const = default;
};

// The window or the display that the user annotates.
struct Target {
    std::string          mode = "window", app = {}, title = {};
    uint64_t             display_id = 0;
    Frame                frame      = {};  // In points.
    std::string          url = {}, bundle_id = {};
    std::vector<Unknown> extra = {};
    bool operator==(const Target &) const = default;
};

// A word, or a segment of the speech.
struct Words {
    int64_t     t0 = 0, t1 = 0;
    std::string text = {};
    bool operator==(const Words &) const = default;
};
struct Transcript {
    std::string        source = "hex", text = {};
    std::vector<Words> segments = {}, words = {};
    bool               estimated = false;  // The model gave no word times.
    bool operator==(const Transcript &) const = default;
};

struct Dot {
    int32_t x = 0, y = 0;
    int64_t dt = 0;  // From the start of the stroke.
    bool operator==(const Dot &) const = default;
};
struct Stroke {
    int64_t          t0 = 0, t1 = 0, fw = 0, fh = 0;  // The size of the canvas in points gives the proportions.
    std::string      color = {};
    double           width = 0;
    std::string      tool = {};
    std::vector<Dot> points = {};
    bool operator==(const Stroke &) const = default;
    [[nodiscard]] bool laser() const { return tool == "laser" || tool == "5"; }
};

struct Box {
    double x0 = 0, y0 = 0, x1 = 0, y1 = 0;  // 0 ... 1
    bool operator==(const Box &) const = default;
    [[nodiscard]] double width() const { return x1 - x0; }
    [[nodiscard]] double height() const { return y1 - y0; }
    [[nodiscard]] Box    with(const Box & b) const { return { std::min(x0, b.x0), std::min(y0, b.y0), std::max(x1, b.x1), std::max(y1, b.y1) }; }
};

// One or more strokes that belong together.
struct Mark {
    std::string           id      = {};
    std::vector<uint64_t> strokes = {};  // Places in Annotation::strokes.
    int64_t               t0 = 0, t1 = 0;
    Box                   box   = {};
    std::string           shape = "freehand", description = {}, frame = {}, label = {};
    bool operator==(const Mark &) const = default;
};

struct Event {
    int64_t     t    = 0;
    std::string kind = {};  // "click", "key", "scroll", "app", ...
    int64_t     x = 0, y = 0;
    std::string detail = {}, raw_json = {};
    bool operator==(const Event &) const = default;
};

struct Keyframe {
    uint64_t    index  = 0;  // From 1.
    int64_t     t      = 0;
    std::string reason = {}, file = {}, clean_file = {}, event = {}, said = {}, mark_id = {};
    bool operator==(const Keyframe &) const = default;
    [[nodiscard]] bool shows(const Mark & m) const { return (!file.empty() && m.frame == file) || (!mark_id.empty() && m.id == mark_id); }
};

struct Destination {
    std::string session = {}, title = {}, via = {};
    int64_t     sent_at_ms = 0;
    std::string server     = {};
    bool operator==(const Destination &) const = default;
};

struct Annotation {
    uint32_t                   version = 1;
    std::string                id      = {};
    int64_t                    created_at_ms = 0, duration_ms = 0;
    Target                     target     = {};
    std::optional<Transcript>  transcript = {};
    std::vector<Stroke>        strokes    = {};
    std::vector<Mark>          marks      = {};
    std::vector<Event>         events     = {};
    std::vector<Keyframe>      keyframes  = {};
    std::string                contact_sheet = {}, video = {};
    int64_t                    video_offset_ms = 0;  // The capture time of the first frame of the video.
    std::string                audio = {};
    int64_t                    audio_stopped_at_ms = 0;  // 0: the audio is complete.
    std::optional<Box>         autocrop     = {};
    std::vector<std::string>   clean_frames = {};
    std::optional<Destination> destination  = {};
    bool                       pinned       = false;
    std::vector<Unknown>       extra        = {};
    bool operator==(const Annotation &) const = default;
};

struct Package {
    Annotation           annotation = {};
    std::vector<Unknown> extra      = {};
    bool                 wrapped    = true;  // False: a file of an old version, which has only the annotation.
};

Result<Package> parse_package(std::string_view text);
std::string     to_json(const Package & package);
void            to_json(json::Writer & w, const Annotation & a);
void            to_json(json::Writer & w, const Target & t);
void            to_json(json::Writer & w, const Box & b);
void            to_json(json::Writer & w, const std::vector<Dot> & points);

std::string clock(int64_t ms);  // "0:04", "61:10"

}  // namespace cex::annotate
