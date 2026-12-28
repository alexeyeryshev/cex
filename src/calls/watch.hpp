// What `Calls` learns from other apps. CoreAudio tells when an app starts to use the microphone, and the Accessibility
// functions of macOS show the page of a browser. Nothing here asks the user for a permission. The slow questions run on
// other threads. Main thread only.
#pragma once
#include "../base/signal.hpp"
#include "catalog.hpp"

namespace cex {

// The call apps and the browsers that use the microphone, after each change. At the start there is no call.
[[nodiscard]] Subscription watch_microphone_users(Fn<void(std::vector<Call>)> changed);

// A function that finds the page with the call in the windows of a browser. The page is empty if the browser does not
// show it, or without the permission for Accessibility.
Fn<void(const std::string & browser, Fn<void(Page)> done)> browser_reader();

}  // namespace cex
