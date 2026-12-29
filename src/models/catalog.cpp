#include "catalog.hpp"

#include "../base/text.hpp"

#include <algorithm>

namespace cex {
namespace {

constexpr Language kLanguages[] = {  // In the order of the list.
    { "ar", "Arabic" }, { "az", "Azerbaijani" }, { "bn", "Bangla" }, { "bg", "Bulgarian" }, { "yue", "Cantonese" }, { "ca", "Catalan" },
    { "hr", "Croatian" }, { "cs", "Czech" }, { "da", "Danish" }, { "nl", "Dutch" }, { "en", "English" }, { "et", "Estonian" }, { "fil", "Filipino" },
    { "fi", "Finnish" }, { "fr", "French" }, { "de", "German" }, { "el", "Greek" }, { "he", "Hebrew" }, { "hi", "Hindi" }, { "hu", "Hungarian" },
    { "id", "Indonesian" }, { "it", "Italian" }, { "ja", "Japanese" }, { "km", "Khmer" }, { "ko", "Korean" }, { "lv", "Latvian" },
    { "lt", "Lithuanian" }, { "mk", "Macedonian" }, { "ms", "Malay" }, { "mt", "Maltese" }, { "zh", "Mandarin Chinese" }, { "no", "Norwegian" },
    { "fa", "Persian" }, { "pl", "Polish" }, { "pt", "Portuguese" }, { "ro", "Romanian" }, { "ru", "Russian" }, { "sk", "Slovak" },
    { "sl", "Slovenian" }, { "es", "Spanish" }, { "sv", "Swedish" }, { "th", "Thai" }, { "tr", "Turkish" }, { "uk", "Ukrainian" },
    { "vi", "Vietnamese" },
};

using Codes = const std::string_view[];
constexpr Codes kEnglish = { "en" }, kRussian = { "ru" }, kHebrew = { "he" }, kArabic = { "ar" }, kNorwegian = { "no" }, kSwedish = { "sv" };
constexpr Codes kGranite = { "en", "fr", "de", "es", "pt", "it", "ja" };
constexpr Codes kKorean = { "ko", "en", "ja", "zh", "de", "fr" };
constexpr Codes kCohere = { "en", "fr", "de", "es", "it", "pt", "nl", "pl", "el", "ar", "ja", "zh", "vi", "ko" };
constexpr Codes kEuropean = { "bg", "hr", "cs", "da", "nl", "en", "et", "fi", "fr", "de", "el", "hu", "it", "lv", "lt", "mt", "pl", "pt", "ro", "ru", "sk", "sl", "es", "sv", "uk" };
constexpr Codes kQwen = {
    "zh", "en", "yue", "ar", "de", "fr", "es", "pt", "id", "it", "ko", "ru", "th", "vi", "ja", "tr", "hi", "ms", "nl", "sv", "da", "fi", "pl", "cs", "fil", "fa", "el",
    "ro", "hu", "mk",
};
constexpr Codes kNemotron = {  // This model wants the region too.
    "en-US", "es-ES", "fr-FR", "de-DE", "it-IT", "pt-BR", "nl-NL", "tr-TR", "ru-RU", "uk-UA", "pl-PL", "cs-CZ", "sk-SK", "bg-BG", "hr-HR", "ro-RO", "hu-HU", "sv-SE",
    "da-DK", "fi-FI", "et-EE", "ar-AR", "hi-IN", "ja-JP", "ko-KR", "zh-CN", "vi-VN",
};

using enum ModelFamily;
using enum LanguageHint;
constexpr ModelOffer kSpeech[] = {
    { .id = "parakeet-unified-en-0.6b", .name = "Parakeet 0.6B", .detail = "English", .file = "parakeet-unified-en-0.6b-Q8_0.gguf",
      .url = "https://huggingface.co/handy-computer/parakeet-unified-en-0.6b-gguf/resolve/7e948f21b7bdbac698d3318db9d350f1096f3b6c/parakeet-unified-en-0.6b-Q8_0.gguf",
      .sha256 = "4b50b6dd862bf6e346929aaf4f5eaacec003bfa3f56462d6c874b41ef2f38795", .bytes = 731'357'568, .family = parakeet, .streams = true, .languages = kEnglish, .hint = required },
    { .id = "cohere-transcribe-2.0", .name = "Cohere Transcribe 2.0", .detail = "14 langs", .file = "cohere-transcribe-2.0-Q8_0.gguf",
      .url = "https://huggingface.co/handy-computer/cohere-transcribe-2.0-gguf/resolve/c5ee570b152bafdede71a08da15a10526d889209/cohere-transcribe-2.0-Q8_0.gguf",
      .sha256 = "5541edf296d1c2eac72aa299d653ad750dc1161c8986e1a3df560c3f1507d9ca", .bytes = 2'352'361'856, .family = cohere, .languages = kCohere },
    { .id = "whisper-large-v3-turbo", .name = "Whisper large-v3-turbo", .detail = "99 langs", .file = "whisper-large-v3-turbo-Q8_0.gguf",
      .url = "https://huggingface.co/handy-computer/whisper-large-v3-turbo-gguf/resolve/d222c9f621c1128299248f2ded4d8a1820519780/whisper-large-v3-turbo-Q8_0.gguf",
      .sha256 = "d5e65f2b0828802ae2c231673d31982cebe3a778c95d9494a9f3efee6bd17448", .bytes = 886'381'824, .family = whisper },
    { .id = "qwen3-asr-1.7b", .name = "Qwen3-ASR 1.7B", .detail = "30 langs", .file = "Qwen3-ASR-1.7B-Q8_0.gguf",
      .url = "https://huggingface.co/handy-computer/Qwen3-ASR-1.7B-gguf/resolve/0e0a596e3959c3f3f2ab7d443a5b6f0f4a4bba6f/Qwen3-ASR-1.7B-Q8_0.gguf",
      .sha256 = "9a0d81792dfea2d5f278b8a63deb3ea6e02139ce42c2301f32ea19c4f77526b7", .bytes = 2'185'030'624, .family = qwen, .languages = kQwen },
    { .id = "qwen3-asr-0.6b", .name = "Qwen3-ASR 0.6B", .detail = "30 langs", .file = "Qwen3-ASR-0.6B-Q8_0.gguf",
      .url = "https://huggingface.co/handy-computer/Qwen3-ASR-0.6B-gguf/resolve/e4e16599b900eb0cb36e524514756bb92eb092b7/Qwen3-ASR-0.6B-Q8_0.gguf",
      .sha256 = "f081b2d5e23bd669d92cc331d722a8a0681943b8e6f34b48996fd5c319b5acd8", .bytes = 850'423'456, .family = qwen, .languages = kQwen },
    { .id = "nemotron-3.5-asr-streaming-0.6b", .name = "Nemotron 3.5 ASR", .detail = "27 langs", .file = "nemotron-3.5-asr-streaming-0.6b-Q8_0.gguf",
      .url = "https://huggingface.co/handy-computer/nemotron-3.5-asr-streaming-0.6b-gguf/resolve/53ce288f69326b415aeef030cfcb02a08a8096dd/nemotron-3.5-asr-streaming-0.6b-Q8_0.gguf",
      .sha256 = "b94545b313b3223fda7b2857a52681da813935c2127643d1e9ff0c23d988089c", .bytes = 751'094'240, .family = parakeet, .streams = true, .languages = kNemotron },
    { .id = "parakeet-tdt-0.6b-v3", .name = "Parakeet v3", .detail = "25 langs", .file = "parakeet-tdt-0.6b-v3-Q8_0.gguf",
      .url = "https://huggingface.co/handy-computer/parakeet-tdt-0.6b-v3-gguf/resolve/85ac09ea12fc4b1112fa76810059364bc6adc9de/parakeet-tdt-0.6b-v3-Q8_0.gguf",
      .sha256 = "5859f77944efcd8eafa23a6350731960b2b55b2203df51f319665c807d802cc7", .bytes = 739'508'576, .family = parakeet, .languages = kEuropean, .hint = none },
    { .id = "cohere-transcribe-2.0-nano", .name = "Cohere Transcribe 2.0 Nano", .detail = "14 langs", .file = "cohere-transcribe-2.0-nano-Q8_0.gguf",
      .url = "https://huggingface.co/handy-computer/cohere-transcribe-2.0-nano-gguf/resolve/e964315c3683c5c767418452ccce0819f455ac11/cohere-transcribe-2.0-nano-Q8_0.gguf",
      .sha256 = "2afb16bce03e75f2c25aefc3dbc0eaba8734a98a6ddb3bba50147d6b6fcbcd89", .bytes = 527'797'280, .family = cohere, .languages = kCohere },
    { .id = "cohere-transcribe-03-2026", .name = "Cohere Transcribe", .detail = "14 langs", .file = "cohere-transcribe-03-2026-Q8_0.gguf",
      .url = "https://huggingface.co/handy-computer/cohere-transcribe-03-2026-gguf/resolve/dfa4adebb64f3076b7b6b90b721275cc069cb421/cohere-transcribe-03-2026-Q8_0.gguf",
      .sha256 = "931916663432fd895423a4291a8400221802b288967ca2d435fc5e3141c9e71e", .bytes = 2'410'655'232, .family = cohere, .languages = kCohere, .hint = required },
    { .id = "parakeet-tdt-0.6b-v2", .name = "Parakeet v2", .detail = "English", .file = "parakeet-tdt-0.6b-v2-Q8_0.gguf",
      .url = "https://huggingface.co/handy-computer/parakeet-tdt-0.6b-v2-gguf/resolve/07cee0616125a08ef619729bb47f40ef747e4bc4/parakeet-tdt-0.6b-v2-Q8_0.gguf",
      .sha256 = "f0d0e99cebb6d3b83f1f7069b82b5d3c2e39a54545b0da039cb4bafd9c4e5caa", .bytes = 729'574'912, .family = parakeet, .languages = kEnglish, .hint = required },
    { .id = "fluid-speech-pro", .name = "Fluid Speech Pro", .detail = "25 langs", .file = "fluid-speech-pro-Q8_0.gguf",
      .url = "https://huggingface.co/TalkMate/fluid-speech-pro-gguf/resolve/d59dc79f7e04715c5b0ba07f01106f71ebea97dc/fluid-speech-pro-Q8_0.gguf",
      .sha256 = "c3848e98e1c54add4ff425e183b1f8cdb2a54ba6d576d08b07a07855634d693c", .bytes = 741'819'456, .family = parakeet, .languages = kEuropean, .hint = none },
    { .id = "orukeet", .name = "Orukeet", .detail = "25 langs", .file = "orukeet-Q8_0.gguf",
      .url = "https://huggingface.co/handy-computer/orukeet-gguf/resolve/c5511a3850fce1cbbfa5d94ef815966e1d99275f/orukeet-Q8_0.gguf",
      .sha256 = "68cd64b2a6c3c747f0a9f109884ed75b277c266c0fb8e5888c5a9f4d824fb9f7", .bytes = 739'508'704, .family = parakeet, .languages = kEuropean, .hint = none },
    { .id = "parakeet-ultra", .name = "Parakeet Ultra", .detail = "25 langs", .file = "parakeet-ultra-Q8_0.gguf",
      .url = "https://huggingface.co/handy-computer/parakeet-ultra-gguf/resolve/a1539be1b849ea7463b88343e5277b373d0c4ea9/parakeet-ultra-Q8_0.gguf",
      .sha256 = "007a59761e9258779f189df396b50d12b83bb5b79e66df4b955c230d2f2a0a59", .bytes = 740'363'168, .family = parakeet, .languages = kEuropean, .hint = none },
    { .id = "underdog-bark-3.0-pro", .name = "Underdog Bark 3.0 Pro", .detail = "English", .file = "underdog-bark-3.0-pro-Q8_0.gguf",
      .url = "https://huggingface.co/joshthomasdev/underdog-bark-3.0-pro-gguf/resolve/5c10586263806666c0a8b4905a3346a7c679803e/underdog-bark-3.0-pro-Q8_0.gguf",
      .sha256 = "472d151cc1546bd30629c4c25df3a8e555e8990845843ddafe76800c640e9865", .bytes = 739'508'480, .family = parakeet, .languages = kEnglish, .hint = none },
    { .id = "underdog-bark-3.0-clean", .name = "Underdog Bark 3.0 Clean", .detail = "English", .file = "underdog-bark-3.0-clean-Q8_0.gguf",
      .url = "https://huggingface.co/joshthomasdev/underdog-bark-3.0-clean-gguf/resolve/868701fd53d62c59d759ed1d79e095118f3fa7b9/underdog-bark-3.0-clean-Q8_0.gguf",
      .sha256 = "42ec2f70a3d14842e322391baf5186b2829f271cc7e396aed25580135ae46fae", .bytes = 739'508'480, .family = parakeet, .languages = kEnglish, .hint = none },
    { .id = "granite-speech-5.0-470m-turboctc-multilingual", .name = "Granite Speech 5.0", .detail = "7 langs", .file = "granite-speech-5.0-470m-turboctc-multilingual-Q8_0.gguf",
      .url = "https://huggingface.co/17slever17/granite-speech-5.0-470m-turboctc-multilingual-GGUF/resolve/62f64d9d5ad35989b06caf199cafe7155944a22b/granite-speech-5.0-470m-turboctc-multilingual-Q8_0.gguf",
      .sha256 = "f3efdc05b85b3a764bb5bb7022e69f61cafcecc11605c881c6396a6ed07ec91b", .bytes = 505'663'136, .languages = kGranite, .hint = none },
    { .id = "koasr-nano-450m-v5.1.3", .name = "KoASR Nano 450M", .detail = "Korean+", .file = "koasr-nano-450m-v5.1.3-Q8_0.gguf",
      .url = "https://huggingface.co/minpeter/koasr-nano-450m-gguf/resolve/f052263e538c844f503483e1acc9aaec262c75d9/koasr-nano-450m-v5.1.3-Q8_0.gguf",
      .sha256 = "6d622caeccf1562ae0ba5a58f62c0210abed43f0be16b093015fbf25ab18c93d", .bytes = 527'797'280, .family = cohere, .languages = kKorean },
    { .id = "gigaam-v3-e2e-rnnt", .name = "GigaAM v3", .detail = "Russian", .file = "gigaam-v3-e2e-rnnt-Q8_0.gguf",
      .url = "https://huggingface.co/handy-computer/gigaam-v3-e2e-rnnt-gguf/resolve/3efd5b39882ceadca5570a8fb9fa1a2c801d6d6d/gigaam-v3-e2e-rnnt-Q8_0.gguf",
      .sha256 = "78d63b47723b7f8d78c6113a6ef983b5a86e2a86f6c273e1f5cb6967b1c4467a", .bytes = 273'724'832, .languages = kRussian, .hint = none },
    { .id = "ivrit-whisper-large-v3-turbo", .name = "ivrit.ai Whisper large-v3-turbo", .detail = "Hebrew", .file = "ivrit-whisper-large-v3-turbo-Q8_0.gguf",
      .url = "https://huggingface.co/adolan/ivrit-whisper-large-v3-turbo-gguf/resolve/a12befaff80add995ac6a8fe10cbb7f38438c7b5/ivrit-whisper-large-v3-turbo-Q8_0.gguf",
      .sha256 = "23756afa3d3c52cd3cb55e259c8373373eba6d19c3858a67531ba2772b7f272f", .bytes = 886'381'536, .family = whisper, .languages = kHebrew, .hint = required },
    { .id = "qwencleo-asr-1.7b", .name = "QwenCleo-ASR 1.7B", .detail = "Arabic", .file = "QwenCleo-ASR-1.7B-Q8_0.gguf",
      .url = "https://huggingface.co/reomar15/QwenCleo-ASR-transcribe-cpp-GGUF/resolve/08c66976a0496e1e3f1a88965eea123631e634fa/QwenCleo-ASR-1.7B-Q8_0.gguf",
      .sha256 = "43bae9d5d7a26684b4a0faf1abc6e872b5825cc9147dbb7200da9ff4c5d12f87", .bytes = 2'185'030'816, .family = qwen, .languages = kArabic, .hint = required },
    { .id = "nb-whisper-medium", .name = "NB-Whisper Medium", .detail = "Norwegian", .file = "ggml-model-q5_0.bin",
      .url = "https://huggingface.co/NbAiLab/nb-whisper-medium/resolve/0ed074d5985bd56ca4140159a9dbffbc3fb5117e/ggml-model-q5_0.bin",
      .sha256 = "18733de634af639a43b0f8c5f5a2ea0920de4c5b32a5570ec130981581c0e5e7", .bytes = 539'212'484, .family = whisper, .languages = kNorwegian, .hint = required },
    { .id = "kb-whisper-medium", .name = "KB-Whisper Medium", .detail = "Swedish", .file = "kb-whisper-medium-q5_0.bin",
      .url = "https://huggingface.co/KBLab/kb-whisper-medium/resolve/0abe10b9d7f75d0902656e5c06c5c4d549604dc5/ggml-model-q5_0.bin",
      .sha256 = "7f8762e0ade9e0073674c0d5acae942a0b1ea98add9baa008ee89c94eaba43d0", .bytes = 539'212'484, .family = whisper, .languages = kSwedish, .hint = required },
};
constexpr ModelOffer kCleanup = { .id = "cleanup", .name = "Smart Cleanup", .file = "HexCleanupTagger-3-macos.zip",
                                .url = "https://github.com/anomalyco/hex/releases/download/model-cleanup-tagger-3/HexCleanupTagger-3-macos.zip",
                                .sha256 = "7fe0c6d2d0330ad0ed7ceaf82c518cef4c04b12b28dfd12490a7dca9cdc1f603", .bytes = 30'444'561 };

bool is_auto(std::string_view setting) { return trim(setting).empty() || equal_ascii(trim(setting), "auto"); }

// What a model calls the language with this code: "tr", or "tr-TR". Empty if it does not know the language.
std::string_view name_in(const ModelOffer & offer, std::string_view code) {
    const auto at = std::ranges::find_if(offer.languages, [&](std::string_view l) { return equal_ascii(l, code) || (starts_ascii(l, code) && l[code.size()] == '-'); });
    return at == offer.languages.end() ? "" : *at;
}

}  // namespace

std::span<const ModelOffer> speech_offers() { return kSpeech; }
const ModelOffer &          cleanup_offer() { return kCleanup; }
const ModelOffer *          offer_of(std::string_view file) {
    const auto at = std::ranges::find_if(kSpeech, [&](const ModelOffer & o) { return equal_ascii(o.file, file); });
    return at == std::end(kSpeech) ? nullptr : at;
}
std::string model_badge(std::string_view file, bool streams) {
    const ModelOffer *     offer     = offer_of(file);
    const std::string_view languages = offer ? offer->detail : "";
    return std::format("{}{}{}", languages, streams && offer ? " · " : "", streams ? "Live" : "");
}

std::string download_url(const ModelOffer & offer, std::string_view server) {
    constexpr std::string_view kServer = "https://huggingface.co";
    server = trim(server);
    while (server.ends_with('/')) server.remove_suffix(1);
    const bool plain = starts_ascii(server, "https://") && std::ranges::all_of(server, [](char c) { return c > ' ' && c < 0x7f && !std::string_view("@?#\\").contains(c); });
    return plain && offer.url.starts_with(kServer) ? std::format("{}{}", server, offer.url.substr(kServer.size())) : std::string(offer.url);
}
std::string size_label(uint64_t bytes) {
    const uint64_t mb = (bytes + (1 << 19)) >> 20, tenths = (mb + 50) / 100;
    return mb < 1000 ? std::format("{} MB", mb) : std::format("{}.{} GB", tenths / 10, tenths % 10);
}

std::string_view language_name(std::string_view code) {
    if (is_auto(code)) return "Auto";
    const auto at = std::ranges::find_if(kLanguages, [&](const Language & l) { return equal_ascii(l.code, trim(code)); });
    return at == std::end(kLanguages) ? trim(code) : at->name;
}

bool only_english(std::string_view file) {
    constexpr std::string_view kKnown[] = { "parakeet-unified-en", "parakeet-tdt-0.6b-v2", "nemotron-speech-streaming-en", "underdog-bark-3", "underdog_bark_3" };
    if (std::ranges::any_of(kKnown, [&](auto name) { return find_ascii(file, name) != file.npos; })) return true;
    // "en" as a word of its own.
    for (size_t at = find_ascii(file, "en"); at != file.npos; at = find_ascii(file, "en", at + 1)) {
        const auto rest = file.substr(at + 2);
        if (at > 0 && std::string_view(".-_").contains(file[at - 1]) && (rest.empty() || rest[0] == '.' || rest[0] == '-')) return true;
    }
    return false;
}

std::vector<Language> language_choices(std::string_view file) {
    const ModelOffer * offer = offer_of(file);
    if (offer && offer->hint == none) return {};
    if (!offer && only_english(file)) return { { "en", "English" } };
    std::vector<Language> out;
    if (!offer || offer->hint == optional) out.push_back({ "auto", "Auto" });
    std::ranges::copy_if(kLanguages, std::back_inserter(out), [&](const Language & l) { return !offer || offer->languages.empty() || !name_in(*offer, l.code).empty(); });
    return out;
}
std::string shown_language(std::string_view file, std::string_view setting) {
    const ModelOffer * offer = offer_of(file);
    std::string        code  = is_auto(setting) ? "auto" : lower_ascii(trim(setting));
    if (!offer) return code;
    if (offer->languages.size() == 1) return std::string(offer->languages[0]);
    if (code != "auto" && (offer->languages.empty() || !name_in(*offer, code).empty())) return code;
    return offer->hint == required ? "en" : "auto";
}
std::string speech_language(std::string_view file, std::string_view setting) {
    const ModelOffer * offer = offer_of(file);
    std::string        code  = shown_language(file, setting);
    if (code == "auto" || (offer && offer->hint == none)) return {};
    if (!offer) return code;
    // With a fixed Chinese, Qwen loses the English words in a Mandarin sentence.
    if (offer->family == qwen && code == "zh") return {};
    if (offer->languages.empty()) return code == "fil" ? "tl" : code == "nb" ? "no" : code;  // The codes of Whisper.
    return std::string(name_in(*offer, code));
}

}  // namespace cex
