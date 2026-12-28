// The movie that is open in the editor: the user plays it, changes it, and saves the result as a new file. The view in
// `editor.cpp` draws it. A task holds the movie weakly, so an export ends when the editor closes.
#pragma once
#include "editor.hpp"

namespace cex::rec {

struct EditorMovie : std::enable_shared_from_this<EditorMovie>, NoCopy {
    EditorMovie(EditorSystem & s, std::string file) : system(s), path(std::move(file)) {}
    ~EditorMovie() { stop.request_stop(); }

    // The view reads these. The functions below change them.
    EditorSystem &                    system;
    std::string                       path;
    std::shared_ptr<Clip>             clip;  // Empty until the file is read.
    std::unique_ptr<Player>           player;
    Edits                             edits;
    std::vector<FilmPicture>          film, frames;  // For the timeline, and around the current time.
    std::array<std::vector<float>, 2> loudness;      // Of the microphone, and of the Mac.
    double                            time = 0, speed = 1;
    bool                              playing = false, loops = false;
    bool                              precise = false;  // The view shows the single frames.
    std::optional<double>             progress;         // Of an export, from 0 to 1.
    std::string                       note;             // A short message.
    bool                              copied = false;

    Fn<void()>         opened;  // There is a new player.
    Fn<void(bool all)> redraw;  // Without `all`, only the time is different.

    [[nodiscard]] const ClipInfo & info() const;
    [[nodiscard]] std::string      name() const;                                                    // Without the extension.
    [[nodiscard]] double           frame() const { return 1 / std::max(info().frame_rate, 1.0); }  // Its length in seconds.
    [[nodiscard]] ui::Image        picture(double at) const;                                        // The nearest one that is loaded.
    [[nodiscard]] bool             changed() const;

    Task<> load();  // Again after a new name. Then the edits stay.
    Task<> load_film(int count);
    Task<> load_frames();
    void   play(bool on);
    void   seek(double to, bool exact = true);   // A drag needs no exact pictures.
    void   trim(double Edits::*end, double to);  // Moves the start or the end.
    void   reset();
    void   rename(std::string_view typed);
    void   copy();
    Task<> save(std::string to, Edits changes, ExportOptions options, Fn<void()> saved);
    void   cancel_save();
    void   say(std::string text, bool is_copied = false);

  private:
    void moved(double to);

    int              film_size    = 0;
    bool             loads_frames = false;
    std::stop_source stop;
    Timer            note_end;
};

}  // namespace cex::rec
