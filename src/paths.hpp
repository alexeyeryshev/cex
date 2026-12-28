#pragma once
#include <string>

namespace cex {
std::string support_dir(const char * name);  // ~/Library/Application Support/NAME
std::string executable_dir();
std::string history_path();  // In CEX_HOME, or in support_dir("cex"). Makes the folder.
std::string model_path();    // CEX_MODEL, or the Parakeet model that Hex already downloaded
}  // namespace cex
