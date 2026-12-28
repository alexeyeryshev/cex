// A movie for the editor: what the file contains, its pictures and its sound, a player, and the export of a changed copy.
// The player and the export use the same `Edits`, so the user gets what they saw and heard.
//
//     const auto clip = co_await Clip::open(path);
//     const auto film = co_await (*clip)->film({ 0.5, 1.5, 2.5 }, 0.2);
//     co_await (*clip)->save(edits, { .quality = 0.7 }, "/Users/me/Desktop/demo.mp4", [](double done) { ... }, stop);
//
// Main thread only. The slow work runs on other threads. Keep the clip until the end of a task.
#pragma once
#include "../base/async.hpp"
#include "../ui/window.hpp"
#include "layers.hpp"
#include "movie_writer.hpp"

namespace cex::rec {

struct Volume {
    bool                on      = true;
    int                 percent = 100;
    [[nodiscard]] float gain() const { return on ? static_cast<float>(std::clamp(percent, 0, 100)) / 100 : 0; }
    bool                operator==(const Volume &) const = default;
};
// What the user changes in the editor.
struct Edits {
    double start = 0, end = 0;  // The part to keep, in seconds.
    Volume microphone, system;
    Layers layers;  // Only the layers that the user wants to see.
    bool   operator==(const Edits &) const = default;
};

struct ClipInfo {
    std::string           path;
    int64_t               bytes = 0;
    Pixels                size;
    double                seconds = 0, frame_rate = 60;
    bool                  microphone = false, system = false;
    std::optional<Layers> layers;  // Empty if the recording has no file for them.

    [[nodiscard]] Edits unchanged() const { return { .end = seconds, .microphone = { .on = microphone }, .system = { .on = system }, .layers = layers.value_or(Layers{}) }; }
    [[nodiscard]] bool  same(const Edits & edits) const;  // A movie with these edits looks and sounds like the file.
};

struct ExportOptions {
    int    long_edge = 0;  // Of the new movie, in pixels. 0 keeps the size.
    double quality   = 1;  // 1 is the quality of the recording.
};
Pixels      export_size(Pixels size, int long_edge);
int64_t     export_bytes(const ClipInfo & clip, const Edits & edits, const ExportOptions & options);  // An estimate.
std::string estimate_label(int64_t bytes);                                                           // "~1.23 MB".
// Which sound track is the microphone, and which one is the Mac. -1 means that there is none.
std::pair<int, int> sound_tracks(std::span<const std::string> names);

struct FilmPicture {
    double    time = 0;
    ui::Image image;
};

struct Clip : NoCopy {
    static Task<Result<std::shared_ptr<Clip>>> open(std::string path);

    struct Media;  // The objects of macOS.
    ClipInfo               info;
    std::shared_ptr<Media> media;

    // Pictures from about these times.
    Task<std::vector<FilmPicture>> film(std::vector<double> times, double tolerance) const;
    // The loudness in 300 equal parts of the movie. The loudest part is 1.
    Task<std::vector<float>>       loudness(Track track) const;
    // Writes the part that the edits keep. `progress` gets values from 0 to 1.
    Task<Result<>>                 save(Edits edits, ExportOptions options, std::string to, Fn<void(double)> progress, std::stop_token stop) const;
};

// Plays a clip. A test has a player of its own, because this one makes sound.
class Player : NoCopy {
  public:
    virtual ~Player() = default;
    virtual void play(double speed)                = 0;
    virtual void pause()                           = 0;
    virtual void seek(double time, bool exact)     = 0;  // The last call counts, so a drag can call this for each movement.
    virtual void set_volumes(const Edits & edits)  = 0;

    Fn<void(double)> moved;  // The time in the movie, for each frame while it plays.
    Fn<void()>       ended;

    // Shows the picture in a window, below its glass. `over` draws on it, in the coordinates of the window.
    virtual void attach(ui::Window & window, Fn<void(ui::Canvas &)> over) = 0;
    virtual void place(ui::Rect r, float radius, bool draw_over)          = 0;
};
std::unique_ptr<Player> make_player(const Clip & clip);

void open_in_quicktime(const std::string & path);

}  // namespace cex::rec
