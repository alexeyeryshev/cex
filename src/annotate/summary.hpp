// `summary.md`: the text that the agent reads first. It has the words of the user next to the pictures:
//
//     [hex-annotate 0:12 · Safari “Pricing” · /path/of/the/package]
//     Open contact-sheet.png and frames/ in that folder before changing anything: ...
//     - #1 (0:03) “This button must be blue.”
#pragma once
#include "package.hpp"

namespace cex::annotate {

// All text of other apps, such as a window title, stays on its line and cannot look like the first line of a summary.
std::string summary(const Annotation & a, std::string_view folder);

}  // namespace cex::annotate
