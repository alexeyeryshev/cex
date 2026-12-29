// One function for each version of Hex. They add to `HexData` and do not replace what is there.
#pragma once
#include "hex.hpp"

namespace cex {

void read_hex3(HexData & to, const std::string & folder);  // settings.json and history.json
void read_hex4(HexData & to, const std::string & folder);  // history.sqlite

// Keeps the first rule for each phrase. A rule without a phrase goes away.
void keep_first(std::vector<Replacement> & rules);
// Keeps the setting only if Cex accepts the value. Returns false if not.
bool add_value(HexData & to, std::string_view key, std::string_view text);

}  // namespace cex
