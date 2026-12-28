// What the user does with the pointer and the keyboard, and what they see, also in other apps.
//
//     const Subscription s = watch_user([&](const ui::Event & e) { return e.key == key::escape && close(); });
//
// `at` is a point of the screen, and `mods` is always right. macOS tells the keys of other apps only with the permission for
// accessibility. If `f` returns true, a window of this app does not get the event.
#pragma once
#include "../base/signal.hpp"
#include "../router/rules.hpp"
#include "../ui/ui.hpp"

namespace cex::annotate {

[[nodiscard]] Subscription      watch_user(Fn<bool(const ui::Event &)> f);
Mods                            held_modifiers();
std::vector<router::WindowInfo> windows_on_screen();  // Of other apps, from front to back.

}  // namespace cex::annotate
