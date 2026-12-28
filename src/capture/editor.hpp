// The screenshot editor: a picture in a window, with tools on glass above it.
//
//     if (auto picture = load_picture(path)) editor = std::make_unique<shot::Editor>(settings, path, *picture, 2);
//     editor->pin    = [&](const std::string & png) { pins.open(png); };
//     editor->closed = [&] { on_main([&] { editor.reset(); }); };
//
// `Drawing` has the marks and what the pointer does with them, and `Painter` draws them. This class is the window.
#pragma once
#include "../base/async.hpp"
#include "../ui/window.hpp"
#include "painter.hpp"

namespace cex::shot {

enum class Option : uint8_t;  // What a button of the toolbar sets, for example the color.

class Editor : NoCopy {
  public:
    // `scale` is the number of pixels for each point. Without a window, a test draws the editor on a `Stage`.
    Editor(SettingsStore & settings, std::string path, const ui::Image & picture, float scale, bool window = true);

    void draw(ui::Ui & ui);
    void copy();     // The finished picture, to the clipboard.
    void save();     // Into the same file.
    void save_as();
    void close() { closed(); }
    void show();     // In front of the other windows.
    [[nodiscard]] const std::string & path() const { return path_; }
    [[nodiscard]] Drawing &           drawing() { return drawing_; }

    Fn<void(const std::string &)> pin    = [](const std::string &) {};  // Gets a temporary file.
    Fn<void(const std::string &)> reveal = [](const std::string &) {};
    Fn<void()>                    saved = [] {}, closed = [] {};
    Fn<std::string(std::string)>  choose_path;  // The user selects the file for "Save As…". The default is the panel of macOS.

  private:
    enum class Popup : uint8_t { none, option, comment, more, marks, backdrop, send };
    struct Layout;
    struct Typing {
        std::string text;
        ui::Point   at;
        int         mark = -1;  // The text that changes, or -1 for a new one.
    };
    [[nodiscard]] Layout layout(ui::Size window) const;

    void picture(ui::Ui & ui, const Layout & l);
    void pointer(ui::Ui & ui, const Layout & l, const ui::Touch & t);
    void selection(ui::Canvas & c, const Layout & l) const;
    void crop_frame(ui::Canvas & c, const Layout & l) const;
    void text_field(ui::Ui & ui, const Layout & l);
    void toolbar(ui::Ui & ui, const Layout & l);
    void options(ui::Ui & ui, const Layout & l);
    void copy_button(ui::Ui & ui, const Layout & l);
    void keys(ui::Ui & ui);

    void popover(ui::Ui & ui, const Layout & l);
    void sheet(ui::Ui & ui, ui::Rect r, const Fn<void()> & body);
    void colors(ui::Ui & ui);
    void choices(ui::Ui & ui);
    void comment(ui::Ui & ui, const Layout & l);
    void more(ui::Ui & ui, const Layout & l);
    void marks(ui::Ui & ui, const Layout & l);
    void backdrops(ui::Ui & ui, const Layout & l);
    void send(ui::Ui & ui);

    void open(Popup p, Option o = {}, float x = 0);  // Closes it if it is open.
    void finish(bool keep);                                // Ends a text, a comment, or a popover.
    void edit_text(ui::Point at, int mark);
    void edit_comment(int mark);
    void pick(Tool t);
    void choose(const Style & s);
    void travel(bool back);
    void pin_copy();
    bool write(const std::string & path);
    void show_done(bool & which);  // A check on the button, for a moment.

    std::string                 path_;
    Drawing                     drawing_;
    Painter                     painter_;
    float                       zoom_   = 1;
    Popup                       popup_  = Popup::none;
    Option                      option_ = {};
    float                       popup_x_ = 0;  // The left edge of the button that opened it.
    ui::Rect                    front_;        // The open popover, or the text field.
    std::optional<Typing>       typing_;
    std::string                 draft_;        // The comment, or the search in the actions.
    size_t                      chosen_   = 0;  // The action that Return runs.
    bool                        comments_ = false, copied_ = false, saved_ = false;
    Timer                       done_;
    Alive                       alive_;
    std::unique_ptr<ui::Window> window_;
    std::array<Subscription, 2> theme_;
    Subscription                closed_;
};

}  // namespace cex::shot
