// The editor of a recording. It plays the movie, cuts its start and its end, changes the sound, hides the clicks and the
// shortcuts, and exports a new movie. The file of the recording stays as it is.
//
//     RecordingEditor editor(settings);
//     if (!editor.open("/Users/me/Movies/demo.mp4")) reveal_file("/Users/me/Movies/demo.mp4");
//
// There is one window for one movie. Main thread only. A test draws the editor on a `Stage` with an `EditorSystem` of its own.
#pragma once
#include "../system/apps.hpp"
#include "../system/clipboard.hpp"
#include "clip.hpp"

namespace cex {

// What the editor needs from the Mac.
struct EditorSystem {
    Fn<std::unique_ptr<rec::Player>(const rec::Clip &)>                   player      = rec::make_player;
    Fn<std::string(const std::string & name, const std::string & folder)> choose_path = [](const std::string & name, const std::string & folder) {
        return choose_save_path({ .name = name, .folder = folder, .types = { "mp4" } });
    };
    Fn<void(const std::string & path)>                                    reveal      = reveal_file;
    Fn<void(const std::string & path)>                                    quicktime   = rec::open_in_quicktime;
    Fn<bool(const std::string & path)>                                    copy        = [](const std::string & path) { return clipboard::copy_file(path, false); };
};

class RecordingEditor : NoCopy {
  public:
    explicit RecordingEditor(SettingsStore & settings, EditorSystem system = {}, bool windows = true);
    ~RecordingEditor();

    // False if this is not the file of a movie. The movie replaces the one that is open.
    bool               open(const std::string & path);
    void               close();  // Also ends an export.
    [[nodiscard]] bool is_open() const { return view_ != nullptr; }
    void               draw(ui::Ui & ui);

    static constexpr ui::Size kWindow{ 1024, 679 }, kSmallest{ 389, 548 };

  private:
    struct View;

    SettingsStore &             settings_;
    EditorSystem                system_;
    bool                        windows_;
    std::unique_ptr<ui::Window> window_;
    std::vector<Subscription>   subscriptions_;
    std::unique_ptr<View>       view_;  // Of the movie that is open.
    Alive                       alive_;
};

}  // namespace cex
