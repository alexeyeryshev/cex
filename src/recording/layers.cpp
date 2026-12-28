#include "layers.hpp"

#include "../base/files.hpp"
#include "../base/json.hpp"

#include <algorithm>
#include <ranges>

namespace cex::rec {
namespace {

constexpr size_t   kMaxFile = 1 << 20, kMaxEvents = 4096, kMaxLabel = 64;
constexpr double   kClickTime = 0.45, kKeyTime = 0.90;
constexpr ui::Size kPreview{ 908, 343 };  // The preview in the editor at its first size. There, one unit is one point.

double length(const LayerEvent & e) { return e.kind == LayerEvent::Kind::key ? kKeyTime : kClickTime; }
bool   visible(const LayerEvent & e, const Layers & layers) { return e.kind == LayerEvent::Kind::key ? layers.shortcuts : layers.clicks; }
bool   active(const LayerEvent & e, const Layers & layers, double time) { return visible(e, layers) && time >= e.time && time <= e.time + length(e); }

std::optional<LayerEvent> read_event(const json::Value & v) {
    LayerEvent        e{ .time = v.find("t_ms") ? v.real("t_ms", -1) / 1000 : v.real("t", -1) };
    const std::string kind = v.str("kind");
    if (!(e.time >= 0 && e.time < 1e6)) return {};
    if (kind == "key") {
        e.kind  = LayerEvent::Kind::key;
        e.label = v.str("label");
        return !e.label.empty() && count_chars(e.label) <= kMaxLabel ? std::optional(e) : std::nullopt;
    }
    if (kind != "click" || !v.find("x") || !v.find("y")) return {};
    e.kind = v.str("button") == "right" ? LayerEvent::Kind::right_click : LayerEvent::Kind::click;
    e.at   = { static_cast<float>(v.real("x")), static_cast<float>(v.real("y")) };
    return std::isfinite(e.at.x) && std::isfinite(e.at.y) ? std::optional(e) : std::nullopt;
}

}  // namespace

std::string layers_path(std::string_view movie) { return std::format("{}.hex-layers.json", movie); }

Result<> save_layers(const std::string & movie, const Layers & layers) {
    const std::string path = layers_path(movie);
    if (const auto old = file_info(path); old && (old->folder || old->link)) return fail("{} is not a file", path);
    const auto   fixed = [](double v) { return std::format("{:.2f}", v); };
    json::Writer w;
    w.open()("version", 1).raw("width", fixed(layers.size.w)).raw("height", fixed(layers.size.h));
    w("camera", layers.camera)("drawing", layers.drawing)("clicks", layers.clicks)("shortcuts", layers.shortcuts);
    w.open("events", '[');
    for (const LayerEvent & e : layers.events) {
        const bool key = e.kind == LayerEvent::Kind::key;
        w.open()("kind", key ? "key" : "click")("t_ms", std::llround(e.time * 1000));
        if (key) w("label", e.label);
        else w("button", e.kind == LayerEvent::Kind::right_click ? "right" : "left").raw("x", fixed(e.at.x)).raw("y", fixed(e.at.y));
        w.close();
    }
    w.close().close();
    return write_file(path, w.text());
}

std::optional<Layers> load_layers(const std::string & movie) {
    const std::string path = layers_path(movie);
    const auto        info = file_info(path);
    if (!info || info->folder || info->link || info->size > static_cast<int64_t>(kMaxFile)) return {};
    const auto text = read_file(path, kMaxFile);
    const auto root = text ? json::parse(*text) : std::nullopt;
    if (!root || !root->object()) return {};
    const json::Value * nested = root->find("captured");
    const json::Value & flags  = nested && nested->object() ? *nested : *root;
    Layers              out{ .camera = flags.flag("camera"), .drawing = flags.flag("drawing"), .clicks = flags.flag("clicks"), .shortcuts = flags.flag("shortcuts") };
    if (const double w = root->real("width"), h = root->real("height"); w > 0 && h > 0 && w < 1e6 && h < 1e6) out.size = { static_cast<float>(w), static_cast<float>(h) };
    for (const json::Value & v : root->list("events") | std::views::take(kMaxEvents))
        if (auto e = read_event(v)) out.events.push_back(std::move(*e));
    std::ranges::stable_sort(out.events, {}, &LayerEvent::time);
    return out;
}

std::string shortcut_label(KeyCode key, Mods mods) {
    static constexpr std::pair<KeyCode, std::string_view> kMore[] = { { 53, "Esc" }, { 76, "Enter" }, { 51, "Delete" }, { 117, "FwdDel" },
                                                                      { 115, "Home" }, { 119, "End" }, { 116, "PgUp" }, { 121, "PgDn" } };
    const auto  more = std::ranges::find(kMore, key, [](const auto & k) { return k.first; });
    std::string name = more != std::end(kMore) ? std::string(more->second) : key_name(key);
    if (key == key::space || key == key::microphone || name.starts_with("Key")) return {};
    if (name.size() == 1 && !(is_alnum(name[0]) && (mods & (mod::cmd | mod::ctrl)))) return {};
    return std::format("{}{}{}{}{}", mods & mod::ctrl ? "⌃" : "", mods & mod::opt ? "⌥" : "", mods & mod::shift ? "⇧" : "", mods & mod::cmd ? "⌘" : "", name);
}

bool layers_show(const Layers & layers, double time) {
    return std::ranges::any_of(layers.events, [&](const LayerEvent & e) { return active(e, layers, time); });
}

std::vector<double> layer_times(const Layers & layers, double step) {
    std::vector<double> out;
    for (const LayerEvent & e : layers.events)
        // One step after the end, nothing is there.
        for (double t = std::ceil(e.time / step); visible(e, layers) && t * step <= e.time + length(e) + step; ++t) out.push_back(t * step);
    std::ranges::sort(out);
    const auto same = std::ranges::unique(out);
    out.erase(same.begin(), same.end());
    return out;
}

void draw_layers(ui::Canvas & canvas, ui::Rect video, const Layers & layers, double time) {
    using namespace ui;
    const float        unit   = std::max(video.w / kPreview.w, video.h / kPreview.h);
    const Size         source = layers.size.w > 0 ? layers.size : video.size();
    const LayerEvent * key    = nullptr;
    for (const LayerEvent & e : layers.events) {
        if (!active(e, layers, time)) continue;
        if (e.kind == LayerEvent::Kind::key) {
            key = &e;
            continue;
        }
        // A ring that grows and disappears.
        const float u = static_cast<float>((time - e.time) / kClickTime), left = 1 - u, r = (6 + 22 * (1 - left * left)) * unit;
        const Color color = e.kind == LayerEvent::Kind::right_click ? Color{ 0.635f, 0.737f, 1 } : kWhite;
        const Point c{ video.x + e.at.x / source.w * video.w, video.y + e.at.y / source.h * video.h };
        const Path  ring = Path().ellipse({ c.x - r, c.y - r, 2 * r, 2 * r });
        canvas.fill(ring, fade(color, 0.16f * left * left));
        canvas.stroke(ring, fade(kBlack, 0.315f * left), { .width = 3.5f * unit });
        canvas.stroke(ring, fade(color, 0.90f * left), { .width = 2 * unit });
    }
    if (!key) return;
    const double since = time - key->time;
    const float  alpha = static_cast<float>(std::min({ since / 0.08, (kKeyTime - since) / 0.25, 1.0 }));
    const Font   font{ .size = 13 * unit, .weight = Weight::medium };
    const float  w = std::min(video.w - 24 * unit, text_width(key->label, font) + 22 * unit), h = 28 * unit;
    if (alpha <= 0.01f || w <= 16 * unit || video.h <= h + 20 * unit) return;
    const Rect pill{ video.center().x - w / 2, video.bottom() - 14 * unit - h, w, h };
    canvas.box(pill, { 0.09f, 0.09f, 0.10f, 0.82f * alpha }, { fade(kWhite, 0.18f * alpha), 0.5f * unit }, 8 * unit);
    canvas.text(pill.inset(8 * unit, 0), key->label, font, gray(250, 0.96f * alpha), Align::center);
}

}  // namespace cex::rec
