#pragma once
#include <expected>
#include <string>
#include <vector>

namespace cex {
// Decodes a file to 16 kHz mono float PCM.
std::expected<std::vector<float>, std::string> read_audio(const char * path);
}
