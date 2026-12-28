// Native menus.
#pragma once
#include "../input/binding.hpp"
#include "geometry.hpp"

#include <functional>

#ifdef __OBJC__
@class NSMenu;
#endif

namespace cex::ui {

class Ui;
// Draws a row of a menu, and returns what a click does. The menu closes before that. The row has no animations.
using RowView = std::function<std::function<void()>(Ui &)>;

struct MenuItem {
    std::string           title;
    std::string           symbol;         // An SF Symbol.
    std::string           key;            // The shortcut to show, for example "v". Only for the menu bar.
    Mods                  mods     = 0;   // The modifiers of the shortcut.
    std::string           detail;         // Gray text after the title.
    bool                  checked = false, enabled = true, separator = false, header = false;
    bool                  red = false;    // A red symbol, for example to stop a recording.
    std::vector<MenuItem> children;
    std::function<void()> action;
    RowView               view;           // Draws the row in place of the title.
    Size                  size;           // Of the view. The menu can make it wider.

    static MenuItem line() { return { .separator = true }; }
};

#ifdef __OBJC__
// The menu owns the actions.
NSMenu * make_menu(std::vector<MenuItem> items);
#endif

}  // namespace cex::ui
