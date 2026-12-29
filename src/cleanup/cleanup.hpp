// The clean-up model: removes filler words and false starts, writes numbers with digits, and corrects marks and case.
// Main thread only.
//
//     cleanup.load(models.cleanup_folder());   // At the start of the app, if `settings.cleanup_enabled` is on.
//     cleanup.warm();                          // At the start of a recording.
//     if (wants_cleanup(settings, mode, model.file, heard, text)) text = co_await cleanup.run(text, { mode.style, model.family }, stop);
#pragma once
#include "../base/async.hpp"
#include "../base/signal.hpp"
#include "../models/models.hpp"
#include "../store/rules.hpp"

namespace cex {

// The model knows only English. It does not get a text of numbers, because a number is correct as the user says it.
// `heard` is `Transcript::language`. If neither the settings nor the model tell the language, macOS finds it in the text.
bool wants_cleanup(const Settings & settings, const Mode & mode, std::string_view model_file, std::string_view heard, std::string_view text);
// False if the text is too short to be sure.
bool is_english(std::string_view text);

class Cleanup : NoCopy {
  public:
    Cleanup();
    ~Cleanup();
    // Loads the model in the background. An empty path unloads it. After an error, the next call tries again.
    void               load(const std::string & folder);
    [[nodiscard]] bool ready() const { return model_ != nullptr; }
    // Reads the weights again, because macOS can remove them from memory when nobody uses them.
    void               warm();

    struct Options {
        Style       style  = Style::polished;
        ModelFamily family = ModelFamily::parakeet;  // The errors of each speech model are different.
        bool        operator==(const Options &) const = default;
    };
    // Returns the text without a change if the model is not ready, if it fails, or after the time limit: 350 ms, and up to one
    // second for a long text.
    Task<std::string> run(std::string text, Options options, std::stop_token stop = {});

    Signal<> changed;  // `ready` changed, or the model did not load.

  private:
    struct Model;
    std::shared_ptr<const Model> model_;
    std::string                  folder_;
    SerialQueue                  queue_;  // One prediction at a time.
    Alive                        alive_;
};

}  // namespace cex
