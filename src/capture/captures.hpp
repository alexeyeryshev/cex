// Screenshots, text recognition, and the files of all captures. Main thread only.
//
//     Captures captures(settings, permissions);
//     captures.hooks.record = [&](const Selection & s) { ... };   // The recording is another module.
//     captures.start(CaptureMode::area);                          // For a menu, a shortcut, or a command. A second call cancels.
//     if (captures.key(k, mods, repeat)) return;                  // Escape and Space, while another app has the keyboard.
//     captures.add({ path, CaptureKind::recording });             // A new movie.
//
// Nothing exists before the first capture: no window, and no object of ScreenCaptureKit or Vision.
#pragma once
#include "../system/apps.hpp"
#include "../system/permissions.hpp"
#include "picker.hpp"
#include "pins.hpp"
#include "store.hpp"
#include "thumbnails.hpp"
#include "toast.hpp"

namespace cex {

namespace shot {
class Editor;
}

// What other modules add to the captures. The app sets these functions at the start.
struct CaptureHooks {
    std::function<bool()>                    recording      = [] { return false; };  // A screen recording runs.
    std::function<void(const Selection &)>   record         = [](const Selection &) {};
    std::function<bool()>                    stop_recording = [] { return false; };  // The shortcut again, while it runs.
    std::function<void(const std::string &)> edit_video     = reveal_file;

    std::function<bool()>                    annotating        = [] { return false; };
    std::function<void()>                    annotate          = [] {};
    std::function<std::vector<Capture>()>    annotations       = [] { return std::vector<Capture>(); };  // For the page.
    std::function<void(const Capture &)>     deliver           = [](const Capture &) {};                 // Sends an annotation to an app.
    std::function<bool()>                    auto_delivery     = [] { return false; };
    std::function<void(bool)>                set_auto_delivery = [](bool) {};
    std::function<int()>                     failed_deliveries = [] { return 0; };
    std::function<void()>                    retry_deliveries  = [] {};
};

// What the captures need from macOS. A test replaces it.
struct CaptureSystem {
    bool                                        windows = true;  // False: no window opens.
    Fn<Task<Result<Picture>>(ShotTarget, bool)> shoot   = take_picture;
    Fn<Task<std::vector<FrozenScreen>>()>       freeze  = freeze_screens;
    Fn<Task<Result<std::string>>(ui::Image)>    read    = read_text;
    Fn<bool()>                                  allowed;  // The default asks `Permissions`.
    Fn<void()>                                  request;  // The same.
    Fn<Result<>(const std::string &)>           trash   = trash_file;
    Fn<void(const std::string &)>               reveal  = reveal_file;
};

class Captures : NoCopy {
  public:
    // `shooting`: the user selected, and the picture or its text is not ready. The app waits for this before it quits.
    enum class Phase : uint8_t { idle, picking, countdown, shooting };

    Captures(SettingsStore & settings, Permissions & permissions, CaptureSystem system = {});
    ~Captures();

    // False if captures are off, or if the permission is missing. While the user selects or waits, this cancels.
    bool start(CaptureMode mode);
    void cancel();
    bool key(KeyCode k, Mods mods, bool repeat = false);  // False if no capture wants the key.
    [[nodiscard]] Phase phase() const { return phase_; }
    // The picker calls this. A test calls it instead of the user.
    void picked(std::optional<Selection> selection);

    // A new file of this or another module: updates the list, and shows a thumbnail.
    void add(Thumbnail capture);

    // What the user does with a file, in the list or on a thumbnail.
    void open(const std::string & path);  // In an editor, or else in the Finder.
    void copy(const std::string & path);  // The file with its picture, or the path of an annotation.
    void pin(const std::string & path) { pins_.open(path); }
    void trash(const std::string & path);
    void reveal(const std::string & path) { system_.reveal(path); }
    void reveal_folder();

    [[nodiscard]] std::vector<Capture> list();  // Newest first, with the annotations.
    [[nodiscard]] bool                 allowed() const { return system_.allowed(); }
    void                               request_permission() { system_.request(); }
    [[nodiscard]] const std::string &  last_error() const { return last_error_; }
    [[nodiscard]] shot::Editor *       editor() const { return editor_.get(); }
    [[nodiscard]] ThumbnailStack &     thumbnails() { return stack_; }  // `push` shows the card of an older file again.

    CaptureHooks                hooks;
    CaptureStore                store;
    SettingsStore &             settings;
    Permissions &               permissions;
    Toast                       toast;    // Also for the errors of a recording.
    Signal<>                    changed;  // The list or the phase.
    Signal<const std::string &> note;     // A short text for the user, such as "Copied capture to clipboard".

  private:
    void                  set_phase(Phase p);
    void                  fail_with(std::string message);
    void                  open_picker(CaptureMode mode);
    void                  close_picker();
    Task<>                freeze(CaptureMode mode);
    void                  count_down();
    Task<Result<Picture>> picture_of(ShotTarget target, bool scale_1x);
    Task<>                shoot(Selection s);
    Task<>                recognize(Selection s);
    void                  finish();
    Task<>                edit(std::string path);
    void                  thumbnail(ThumbnailAction action, const Thumbnail & capture);

    CaptureSystem                 system_;
    Phase                         phase_ = Phase::idle;
    std::unique_ptr<Picker>       picker_;
    std::vector<FrozenScreen>     frozen_;   // What the user sees while they select.
    int                           run_ = 0;  // Counts the pickers, because the pictures for an old one can be late.
    Selection                     waiting_;  // For the countdown.
    Clock::time_point             due_, trash_until_;
    Timer                         timer_;
    std::optional<CaptureMode>    next_;     // The user started this during `shooting`.
    bool                          space_ = false;  // The user pressed Space before the picker opened.
    std::string                   last_error_, trash_asked_;
    ThumbnailStack                stack_;
    Pins                          pins_;
    std::unique_ptr<shot::Editor> editor_;
    Alive                         alive_;
};

}  // namespace cex
