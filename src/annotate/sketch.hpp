// Finds out what the user drew: near strokes become one mark, and a mark gets the name of its shape.
//
//     std::vector<Mark> marks = group_marks(strokes);          // marks[0].shape == "arrow"
//     std::optional<Box> crop = crop_around(marks, clicks);    // The part of the screen that matters.
#pragma once
#include "package.hpp"

namespace cex::annotate {

// Removes the points that are nearer than `tolerance` to the line between their neighbors.
void simplify(Stroke & s, double tolerance);

std::vector<Mark>  group_marks(std::span<const Stroke> strokes);
std::optional<Box> crop_around(std::span<const Mark> marks, std::span<const Event> events);

}  // namespace cex::annotate
