// Keeps the models in memory that the next dictation needs: the speech model of the settings, a second one for the live
// words if the first one cannot write them, and the clean-up model.
//
//     ModelKeeper keeper(settings, models, speech, cleanup);
//     keeper.start();                 // Loads the models, and follows the settings and the downloads.
//     const auto use = keeper.use();  // The speech models stay while this lives.
//
// If the user wants it, the speech models leave the memory some minutes after the last use, and the next `use` loads them
// again. Main thread only.
#pragma once
#include "../asr/speech.hpp"
#include "../cleanup/cleanup.hpp"

namespace cex {

class ModelKeeper : NoCopy {
  public:
    ModelKeeper(SettingsStore & settings, Models & models, Speech & speech, Cleanup & cleanup, Speech::Library library = EngineLibrary::load)
        : settings_(settings), models_(models), speech_(speech), cleanup_(cleanup), draft_(library) {}
    void start();
    void load();  // Again, after a model did not start.

    // Each job of a speech model needs this: a dictation, a meeting, or a file.
    [[nodiscard]] std::shared_ptr<void> use();
    // The model that writes the live words. Null if the user does not want them, or if no model can write them.
    [[nodiscard]] Speech * live(bool hands_free);
    // The models left the memory, but they are ready for the next dictation.
    [[nodiscard]] bool     resting() const { return resting_; }
    // The file name of the speech model, or of the model that starts now.
    [[nodiscard]] std::string file() const;
    // The language and the names of the user, for each job of the speech model. A mode can have a language of its own.
    [[nodiscard]] SpeechOptions options(std::string_view language_of_mode = {}) const;
    // What the model of `live` calls this language: "de-DE" for "de".
    [[nodiscard]] std::string draft_language(std::string_view language_of_mode = {}) const;

  private:
    void               update();
    void               rest_later();
    [[nodiscard]] bool needs_words(bool hands_free) const;

    SettingsStore &     settings_;
    Models &            models_;
    Speech &            speech_;
    Cleanup &           cleanup_;
    Speech              draft_;
    LoadOptions         main_wanted_, draft_wanted_;  // The path is empty if there is no such model.
    bool                resting_ = false;
    std::weak_ptr<void> use_;
    Timer               idle_;
    Subscription        on_settings_, on_models_;
    Alive               alive_;
};

}  // namespace cex
