// The folders of Cex.
#pragma once
#include <string>
#include <string_view>

namespace cex {

// The data of the app: $CEX_HOME, or ~/Library/Application Support/cex. `name` is a file or a folder in it.
std::string data_path(std::string_view name = {});
// ~/Library/Application Support/NAME.
std::string support_path(std::string_view name);
std::string home_path(std::string_view name = {});
std::string executable_dir();
// A file in the Resources folder of the app. $CEX_RESOURCES replaces the folder, for tests.
std::string resource_path(std::string_view name);
// The value of an environment variable, or the fallback if the variable is missing or empty.
std::string environment(const char * name, std::string_view fallback = {});

}  // namespace cex
