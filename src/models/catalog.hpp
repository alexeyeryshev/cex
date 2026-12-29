// The speech models that Cex can download, and the languages of each model.
//
//     for (const ModelOffer & offer : speech_offers()) row(offer.name, offer.detail, size_label(offer.bytes));
//     options.language = speech_language(model.file, settings->model_lang);
#pragma once
#include "../base/core.hpp"

#include <span>

namespace cex {

enum class ModelFamily : uint8_t { parakeet, cohere, qwen, whisper, sensevoice, unknown };
template <> inline constexpr auto kNames<ModelFamily> = names<ModelFamily>({
    { ModelFamily::parakeet, "parakeet" }, { ModelFamily::cohere, "cohere" }, { ModelFamily::qwen, "qwen" },
    { ModelFamily::whisper, "whisper" },   { ModelFamily::sensevoice, "sensevoice" }, { ModelFamily::unknown, "unknown" },
});

// What the app can tell a model: nothing, the language if the user selects one, or always a language.
enum class LanguageHint : uint8_t { none, optional, required };

// A model that the app can download.
struct ModelOffer {
    std::string_view id, name, detail;  // "cohere-transcribe-2.0", "Cohere Transcribe 2.0", "14 langs".
    std::string_view file, url, sha256;
    uint64_t         bytes       = 0;
    ModelFamily      family      = ModelFamily::unknown;
    bool             streams     = false;
    std::span<const std::string_view> languages;  // Codes. Empty: all.
    LanguageHint     hint        = LanguageHint::optional;
};
std::span<const ModelOffer> speech_offers();  // A new user sees the first two.
const ModelOffer &          cleanup_offer();  // "cleanup": an archive with the clean-up model.
// The offer with this file name, or null.
const ModelOffer * offer_of(std::string_view file);
// What a model can do, for a list: "English · Live", "14 langs", "Live", or nothing for a file that is not in the catalog.
std::string model_badge(std::string_view file, bool streams);
// `server` replaces https://huggingface.co if it is a plain https address, as $HF_ENDPOINT does for the tools of Hugging Face.
std::string download_url(const ModelOffer & offer, std::string_view server);
// "697 MB", "2.2 GB".
std::string size_label(uint64_t bytes);

struct Language {
    std::string_view code, name;
    bool             operator==(const Language &) const = default;
};
// "Turkish" for "tr". "Auto" for "auto" and for no language.
std::string_view language_name(std::string_view code);

// The rules below use the file name of a model and the setting `Settings::model_lang`.
// A model that is not in the catalog can have all languages, but the name of its file can say that it knows only English.
bool only_english(std::string_view file);
// The languages that the user can select. A list with less than two entries is not worth a control.
std::vector<Language> language_choices(std::string_view file);
// The selected entry of this list.
std::string shown_language(std::string_view file, std::string_view setting);
// The language for `SpeechOptions`, in the form that the model wants. Empty: the model decides.
std::string speech_language(std::string_view file, std::string_view setting);

}  // namespace cex
