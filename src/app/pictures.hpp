// Pictures of the app without a window and with sample data: for documents, and to compare two versions.
//
//     cex --headless-render history.png history --light --press Diff
//     cex --headless-render hud.png hud --mode listening --text "Ship the beta"
//     cex --headless-record frames --scene find --frames 120 --fps 30
#pragma once
#include "../base/command.hpp"
#include "app.hpp"

namespace cex {

// The first word is `--headless-render` or `--headless-record`. The data of the user does not change.
CommandResult draw_pictures(Process & process, CommandWords words);

}  // namespace cex
