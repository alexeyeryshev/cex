// Other apps, files, and links. Main thread only.
#pragma once
#include "../base/core.hpp"
#include "../base/signal.hpp"

#include <span>

namespace cex {

struct AppInfo {
    std::string name, bundle_id;
    int         pid = 0;
    bool        operator==(const AppInfo &) const = default;
};
AppInfo              front_app();
bool                 activate_app(const std::string & bundle_id);
std::vector<AppInfo> running_apps();  // Apps with a Dock icon.
// The first of these apps that runs, also without a Dock icon.
std::optional<AppInfo> running_app(std::span<const std::string_view> bundle_ids);
void                   quit_app(int pid);  // As "Quit" in the menu of the app, so the app can ask the user, or refuse.
// "Chrome" for com.google.Chrome. If the app is not on this Mac, the last part of the id: "Notes" for com.example.notes.
std::string          app_name(const std::string & bundle_id);
// Tells who is in front after each change.
[[nodiscard]] Subscription on_front_app(Fn<void(const AppInfo &)> f);

void     open_url(const std::string & url);
void     open_file(const std::string & path);
void     reveal_file(const std::string & path);  // In the Finder.
Result<> trash_file(const std::string & path);

// The panels of macOS. The result is empty after a cancel.
struct FilePanel {
    std::string              title, button, name, folder;  // `name` is the proposal for a save.
    std::vector<std::string> types;                        // Extensions.
    bool                     folders = false, many = false;
};
std::vector<std::string> choose_files(const FilePanel & panel);
std::string              choose_save_path(const FilePanel & panel);

// The app starts at login. Both work on any thread. macOS can need some time for a change, so do not make it on the main thread.
bool     starts_at_login();  // False also if the user turned the app off in the System Settings. This takes 0.6 ms.
Result<> set_starts_at_login(bool on);

std::string app_version();
std::string bundle_id();

}  // namespace cex
