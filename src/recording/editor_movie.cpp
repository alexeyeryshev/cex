#include "editor_movie.hpp"

#include "../base/files.hpp"
#include "../base/paths.hpp"

namespace cex::rec {
namespace {

constexpr double kMinLength = 0.1, kSame = 0.005;  // Seconds.

// For a name that the user types. Empty if a file cannot have it.
std::string checked_name(std::string_view typed) {
    std::string name(trim(typed));
    if (lower(name).ends_with(".mp4")) name = trim(std::string_view(name).substr(0, name.size() - 4));
    const bool bad = name == "." || name == ".." || name.find_first_of(std::string_view("/:\0", 3)) != std::string::npos || count_chars(name) > 100;
    return bad ? std::string() : name;
}

}  // namespace

const ClipInfo & EditorMovie::info() const {
    static const ClipInfo none;
    return clip ? clip->info : none;
}
std::string EditorMovie::name() const {
    const std::string file = file_name(path);
    return file.substr(0, file.rfind('.'));
}
ui::Image EditorMovie::picture(double at) const {
    const FilmPicture * best = nullptr;
    for (const auto * all : { &film, &frames })
        for (const FilmPicture & p : *all)
            if (!best || std::abs(p.time - at) < std::abs(best->time - at)) best = &p;
    return best ? best->image : ui::Image();
}

Task<> EditorMovie::load() {
    const auto self   = weak_from_this();
    const auto result = co_await Clip::open(path);
    if (self.expired()) co_return;
    if (!result) co_return say(result.error().message);
    const std::shared_ptr<Clip> now = *result;
    if (!std::exchange(clip, now)) edits = info().unchanged();
    playing       = false;
    player        = system.player(*now);
    player->moved = [this](double to) { moved(to); };
    player->ended = [this] { moved(edits.end); };
    player->set_volumes(edits);
    opened();
    seek(time);
    for (size_t i = 0; i < loudness.size(); ++i) {
        auto part = co_await now->loudness(i ? Track::system : Track::microphone);
        if (self.expired()) co_return;
        loudness[i] = std::move(part), redraw(true);
    }
}

Task<> EditorMovie::load_film(int count) {
    if (!clip || std::exchange(film_size, count) == count) co_return;
    const auto          self   = weak_from_this();
    const auto          now    = clip;
    const double        length = now->info.seconds;
    std::vector<double> times;
    for (int i = 0; i < count; ++i) times.push_back(length * (i + 0.5) / count);
    auto pictures = co_await now->film(std::move(times), std::max(0.05, length / (3 * count + 1)));
    if (!self.expired() && film_size == count) film = std::move(pictures), redraw(true);
}

// The exact pictures of the seven frames around the current time. A new time during the work starts it again.
Task<> EditorMovie::load_frames() {
    if (!clip || !precise || std::exchange(loads_frames, true)) co_return;
    const auto self = weak_from_this();
    for (double done = -1; done != time;) {
        const auto          now = clip;
        std::vector<double> times;
        done = time;
        for (int i = -3; i <= 3; ++i) times.push_back(std::clamp(done + i * frame(), 0.0, now->info.seconds));
        auto pictures = co_await now->film(std::move(times), 0);
        if (self.expired()) co_return;
        frames = std::move(pictures), redraw(true);
    }
    loads_frames = false;
}

void EditorMovie::play(bool on) {
    if (!player || playing == on) return;
    playing = on;
    if (on && time >= edits.end - 0.01) seek(edits.start);
    on ? player->play(speed) : player->pause();
    redraw(true);
}
void EditorMovie::seek(double to, bool exact) {
    time = std::clamp(to, edits.start, edits.end);
    if (player) player->seek(time, exact);
    if (exact) start(load_frames());
    redraw(true);
}
void EditorMovie::moved(double to) {
    if (!playing) return;
    if (to < edits.end - kSame) time = std::max(to, edits.start), redraw(false);
    else if (loops) seek(edits.start), player->play(speed);
    else play(false), seek(edits.end);
}

bool EditorMovie::changed() const {
    const Edits none = info().unchanged();
    return clip && (edits.start > kSame || edits.end < none.end - kSame || edits.microphone != none.microphone || edits.system != none.system || edits.layers != none.layers);
}
void EditorMovie::trim(double Edits::*end, double to) {
    const double all = info().seconds;
    edits.*end       = end == &Edits::start ? std::clamp(to, 0.0, std::max(edits.end - kMinLength, 0.0)) : std::clamp(to, std::min(edits.start + kMinLength, all), all);
    if (time < edits.start || time > edits.end) seek(time, false);
    redraw(true);
}
void EditorMovie::reset() {
    edits = info().unchanged();
    if (player) player->set_volumes(edits);
    redraw(true);
}

void EditorMovie::say(std::string text, bool is_copied) {
    note     = std::move(text);
    copied   = is_copied;
    note_end = Timer::once(std::chrono::milliseconds(1600), [this] { note.clear(), copied = false, redraw(true); });
    redraw(true);
}

void EditorMovie::rename(std::string_view typed) {
    const std::string from = path, stem = checked_name(typed), to = std::format("{}/{}.{}", folder_of(from), stem, extension(from));
    if (stem.empty() || stem == name()) return;
    const bool layers = file_info(layers_path(from)).has_value();
    if (file_info(to) || (layers && file_info(layers_path(to)))) return say("Name already exists");
    if (::rename(from.c_str(), to.c_str()) != 0) return say("Rename failed");
    if (layers && ::rename(layers_path(from).c_str(), layers_path(to).c_str()) != 0) return ::rename(to.c_str(), from.c_str()), say("Rename failed");
    path = to;
    start(load());
}

void EditorMovie::copy() {
    if (!clip || progress) return;
    const auto put = [this](const std::string & file) { system.copy(file) ? say("Copied", true) : say("Copy failed"); };
    if (info().same(edits)) return put(path);
    const std::string to = environment("TMPDIR", "/tmp") + "/" + name() + ".mp4";
    start(save(to, edits, {}, [put, to] { put(to); }));
    note = "Copying…";
}

Task<> EditorMovie::save(std::string to, Edits changes, ExportOptions options, Fn<void()> saved) {
    progress = 0, stop = {}, copied = false, note.clear(), note_end.stop();
    redraw(true);
    const auto self   = weak_from_this();
    const auto now    = clip;
    const auto ended  = stop.get_token();
    const auto result = co_await now->save(std::move(changes), options, std::move(to), [this, self, ended](double done) {
        if (!self.expired() && !ended.stop_requested()) progress = done, redraw(true);
    }, ended);
    if (self.expired() || ended.stop_requested()) co_return;
    progress.reset();
    result ? saved() : say(result.error().message);
}
void EditorMovie::cancel_save() { stop.request_stop(), progress.reset(); }

}  // namespace cex::rec
