// The people in a Slack huddle, and who speaks. Slack shows a tile for each person.
//
//     watch = watch_huddle([&](const CallLook & look) { meetings.look(look); });
#pragma once
#include "../base/signal.hpp"
#include "../meetings/voices.hpp"

namespace cex {

// What Slack shows about one person.
struct HuddleTile {
    int                      window = 0;
    bool                     speaking = false;
    std::string              dom_id;              // "huddle-grid-gridcell-CONNECTION_USER"
    std::vector<std::string> names;               // The label on the picture.
    std::string              title, description;  // "View Mira's profile"
};
CallLook read_tiles(std::span<const HuddleTile> tiles);

// Looks at the huddle ten times each second and reports each change, and the same state again after 375 ms. It needs the
// permission for Accessibility, but it does not ask for it. Main thread only.
[[nodiscard]] Subscription watch_huddle(Fn<void(const CallLook &)> seen);

}  // namespace cex
