#include "model_file.hpp"

#include "../base/files.hpp"
#include "../base/text.hpp"

#include <algorithm>
#include <cstring>

namespace cex {
namespace {

constexpr uint32_t kBool = 7, kText = 8, kList = 9;

// Reads the little-endian values of a GGUF file. After the first error, each value is empty.
struct Reader {
    std::span<const uint8_t> rest;
    bool                     ok = true;

    std::span<const uint8_t> take(uint64_t n) {
        if (!ok || n > rest.size()) return ok = false, std::span<const uint8_t>{};
        const auto part = rest.first(n);
        rest            = rest.subspan(n);
        return part;
    }
    template <class T> T number() {
        T          value{};
        const auto bytes = take(sizeof value);
        if (!bytes.empty()) std::memcpy(&value, bytes.data(), sizeof value);
        return value;
    }
    std::string_view text() {
        const auto bytes = take(number<uint64_t>());
        return { reinterpret_cast<const char *>(bytes.data()), bytes.size() };
    }
    void skip(uint32_t type, int depth = 0) {
        constexpr uint8_t kSizes[] = { 1, 1, 2, 2, 4, 4, 4, 1, 0, 0, 8, 8, 8 };
        const uint64_t    size     = type < std::size(kSizes) ? kSizes[type] : 0;
        if (size) {
            take(size);
        } else if (type == kText) {
            text();
        } else if (type == kList && depth < 4) {
            const auto item  = number<uint32_t>();
            const auto count = number<uint64_t>();
            if (item < std::size(kSizes) && kSizes[item]) take(count > rest.size() ? UINT64_MAX : count * kSizes[item]);
            else for (uint64_t i = 0; ok && i < count; ++i) skip(item, depth + 1);  // Each item has some bytes, so this ends.
        } else {
            ok = false;
        }
    }
};

bool has(std::string_view text, std::initializer_list<std::string_view> parts) {
    return std::ranges::any_of(parts, [&](auto p) { return find_ascii(text, p) != text.npos; });
}
bool starts(std::string_view text, std::initializer_list<std::string_view> parts) {
    return std::ranges::any_of(parts, [&](auto p) { return starts_ascii(text, p); });
}
bool is(std::string_view text, std::initializer_list<std::string_view> words) {
    return std::ranges::any_of(words, [&](auto w) { return equal_ascii(text, w); });
}

}  // namespace

ModelHeader read_model_header(std::span<const uint8_t> file) {
    constexpr size_t kEnough = 256 << 10;  // These values come before the words of the model, which can take some megabytes.
    Reader           r{ file.first(std::min(file.size(), kEnough)) };
    const auto       magic   = r.number<uint32_t>();
    const auto       version = r.number<uint32_t>();
    r.number<uint64_t>();  // The number of the tensors.
    const auto  count = r.number<uint64_t>();
    ModelHeader h;
    if (magic != 0x46554747 || (version != 2 && version != 3)) return h;
    for (uint64_t i = 0; r.ok && i < count; ++i) {
        const auto key  = r.text();
        const auto type = r.number<uint32_t>();
        if (type == kText && key == "general.architecture") h.architecture = trim(r.text());
        else if (type == kText && key == "general.name") h.name = r.text();
        else if (type == kBool && key == "stt.capability.streaming") h.streams = r.number<uint8_t>() == 1;
        else r.skip(type);
    }
    std::ranges::replace_if(h.name, [](char c) { return static_cast<unsigned char>(c) < ' ' || c == 0x7f; }, ' ');
    h.name = valid_utf8(h.name) ? one_line(h.name, 64) : "";
    if (!valid_utf8(h.architecture)) h.architecture.clear();
    return h;
}

bool is_speech_file(std::string_view file) {
    if (extension(file) == "bin") return offer_of(file) != nullptr;
    return extension(file) == "gguf" && !starts(file, { "silero", "vad-", "smart-turn" });
}

ModelFamily family_of(std::string_view architecture, std::string_view file) {
    using enum ModelFamily;
    if (!architecture.empty() && !equal_ascii(architecture, "unknown")) {
        if (starts(architecture, { "parakeet", "nemo" })) return parakeet;
        if (starts(architecture, { "cohere" })) return cohere;
        if (starts(architecture, { "qwen" })) return qwen;
        if (starts(architecture, { "whisper" })) return whisper;
        return starts(architecture, { "sensevoice", "funasr" }) ? sensevoice : unknown;
    }
    if (has(file, { "parakeet", "nemo", "fluid-speech", "fluid_speech", "orukeet", "underdog-bark", "underdog_bark" })) return parakeet;
    if (has(file, { "cohere", "koasr" })) return cohere;
    if (has(file, { "qwen" })) return qwen;
    if (has(file, { "whisper", "distil-large", "large-v", "ggml-medium", "ggml-small", "ggml-tiny", "ggml-base", "ggml-model-q5_0.bin" })) return whisper;
    return has(file, { "sensevoice", "funasr" }) ? sensevoice : unknown;
}
bool streams_by_name(std::string_view file) {
    return family_of("", file) == ModelFamily::parakeet && has(file, { "unified", "streaming", "realtime", "cache-aware" });
}

std::string model_stem(std::string_view file) {
    for (const std::string_view end : { ".gguf", ".bin" })
        if (ends_ascii(file, end)) file.remove_suffix(end.size());
    return std::string(file);
}

// Leaves out the format of the numbers ("Q8_0", "Q4_K_M", "BF16") and the words that all models have.
std::string name_from_file(std::string_view file) {
    std::string stem = model_stem(file);
    std::string out;
    std::string words = stem;
    std::ranges::replace(words, '_', '-');
    bool after_format = false;
    for (const std::string_view word : split(words, '-')) {
        if (word.empty()) continue;
        const auto digit_after = [&](size_t n) { return word.size() > n && is_digit(word[n]); };
        const bool format      = (starts(word, { "q", "f" }) && digit_after(1)) || (starts(word, { "iq" }) && digit_after(2)) || is(word, { "bf16" });
        after_format           = format || (after_format && is(word, { "k", "m", "s", "l", "xs", "nl" }));
        if (after_format || is(word, { "0", "1", "unified", "en", "tdt", "ggml" })) continue;
        if (!out.empty()) out += ' ';
        const bool size = is_digit(word[0]) && std::string_view("bBmM").contains(word.back());  // "0.6b"
        if (size || is(word, { "asr" })) std::ranges::transform(word, std::back_inserter(out), upper_ascii);
        else (out += upper_ascii(word[0])) += word.substr(1);
    }
    return out.empty() ? stem : out;
}

}  // namespace cex
