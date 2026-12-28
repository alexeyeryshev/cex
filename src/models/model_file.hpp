// What a model file is. The header of the file says it, else the name of the file: "parakeet-unified-en-0.6b-Q8_0.gguf".
#pragma once
#include "catalog.hpp"

namespace cex {

// The values of a GGUF header that the app shows or needs before it loads the model. Each of them can be missing.
struct ModelHeader {
    std::string         architecture, name;  // "parakeet", "Parakeet Unified EN 0.6B".
    std::optional<bool> streams;
};
// Accepts all bytes: a damaged file has a damaged header, and the engine reports the error.
ModelHeader read_model_header(std::span<const uint8_t> file);

// Not each GGUF file is a speech model: a voice detector is also one.
bool        is_speech_file(std::string_view file);
ModelFamily family_of(std::string_view architecture, std::string_view file);
bool        streams_by_name(std::string_view file);
std::string name_from_file(std::string_view file);  // "Parakeet 0.6B".
std::string model_stem(std::string_view file);      // Without ".gguf" or ".bin".

}  // namespace cex
