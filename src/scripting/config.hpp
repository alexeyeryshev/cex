// The config of the user and the files that it imports, as JavaScript.
//
//     const auto config = read_config("/Users/me/.config/cex");
//     config->files        The first file is the entry: cex.config.ts, cex.config.js, or the config of Hex.
//     config->hash         Names exactly this text. The user approves a hash, not a file name.
//
// An import names a file in the same folder, or one of the modules of host.js. A script cannot read other files.
#pragma once
#include "../base/core.hpp"

namespace cex {

struct ScriptFile {
    std::string name;     // "lib/words.ts", relative to the folder.
    std::string code;     // A JavaScript function, see typescript.hpp.
    std::string imports;  // JSON: the name in the text → the name of the file.
};
struct ScriptConfig {
    std::vector<ScriptFile> files;  // Empty if the folder has no config.
    std::string             hash;
    bool                    fetch = false, exec = false;  // The code asks for these two ways out.
};

// The names of the configs in the folder. More than one is an error for `read_config`.
std::vector<std::string> find_configs(const std::string & folder);
Result<ScriptConfig>     read_config(const std::string & folder);

}  // namespace cex
