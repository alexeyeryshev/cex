// The speech models: which ones exist (catalog.hpp), which ones are on this Mac, and the downloads. Main thread only.
//
//     const Model * m = models.selected();
//     if (m) speech.load({ .path = m->path });
#pragma once
#include "../base/signal.hpp"
#include "../store/settings.hpp"
#include "catalog.hpp"
#include "download.hpp"

#include <functional>

namespace cex {

// A model on this Mac.
struct Model {
    std::string path, file, name;  // "/…/parakeet-unified-en-0.6b-Q8_0.gguf", the last part, and "Parakeet Unified EN 0.6B".
    ModelFamily family   = ModelFamily::unknown;
    uint64_t    bytes    = 0;
    bool        streams  = false;
    bool        verified = false;  // Someone compared the checksum of the file.
    bool        ours     = false;  // A download of Cex. Cex never deletes another file.
    bool        operator==(const Model &) const = default;
};
ModelFamily family_of(std::string_view architecture, std::string_view file);

class Models : NoCopy {
  public:
    // Where the models are. The tests use other values.
    struct Places {
        std::string             own, hex;  // The downloads of Cex, and the models of Hex, which Cex only reads.
        std::vector<ModelOffer> offers;
        bool                    loopback = false;  // Downloads from a server on this Mac.
        static Places           standard();
    };
    explicit Models(SettingsStore & settings, Places places = Places::standard());
    ~Models();

    // The selected model is the first, and then the smallest.
    [[nodiscard]] const std::vector<Model> &    installed() const { return installed_; }
    [[nodiscard]] static std::span<const ModelOffer> offers() { return speech_offers(); }
    // The model of the settings, else a Parakeet model, else a Cohere model, else null.
    [[nodiscard]] const Model * selected() const;
    // A model for the live words in this language, if the selected model cannot stream. Or null.
    [[nodiscard]] const Model * draft(std::string_view language) const;
    [[nodiscard]] const Model * find(std::string_view path_or_name) const;  // "parakeet", a file name, or a path.
    void                        select(const Model & model);
    void                        refresh();  // Looks at the folders again.

    // False for the selected model, for the target of a running download, and for a file that Cex did not download.
    [[nodiscard]] bool can_remove(const Model & model) const;
    // `trash` moves the file to the Trash. The list changes, so `model` ends here.
    Result<> remove(const Model & model, const std::function<Result<>(const std::string & path)> & trash);

    // The folder of the clean-up model, or empty.
    [[nodiscard]] std::string cleanup_folder() const;

    // One download at a time, of an offer or of "cleanup". A stopped download continues later at the same place.
    void                                  download(std::string_view id);
    void                                  cancel_download();
    // Null if nothing happens. After an error, it stays until the next download.
    [[nodiscard]] const std::optional<Download> & current() const { return download_; }

    Signal<>                       changed;     // The list or the download changed.
    Signal<const std::string &>    downloaded;  // The id of an offer that is ready now.

  private:
    [[nodiscard]] std::vector<Model> scan() const;
    [[nodiscard]] bool               is_ours(const std::string & path) const;

    SettingsStore &               settings_;
    Places                        places_;
    std::vector<Model>            installed_;
    std::optional<Download>       download_;
    std::unique_ptr<FileDownload> job_;
    Subscription                  on_settings_;
};

}  // namespace cex
