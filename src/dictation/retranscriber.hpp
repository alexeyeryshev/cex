// Transcribes the recording of a history entry again, for example with a better model.
//
//     Retranscriber again(settings, history, speech, keeper, dictation);
//     const auto done = co_await again.run(id);
//     reply(done ? std::format("ok retranscribed #{} ({}ms): {}", id, done->ms, done->text) : std::format("err {}", done.error().message));
//
// One recording at a time. A dictation needs the model at once, so it stops this work. Main thread only.
#pragma once
#include "../input/shortcuts.hpp"
#include "../store/history.hpp"
#include "model_keeper.hpp"

namespace cex {

class Retranscriber : NoCopy {
  public:
    struct Done {
        std::string text;
        uint32_t    ms = 0;  // The time of the speech model.
    };
    Retranscriber(const SettingsStore & settings, HistoryStore & history, Speech & speech, ModelKeeper & models, DictationControl & dictation);
    ~Retranscriber() { halt("the app ends"); }

    // Writes the new text into the entry. The entry keeps the old text for `HistoryStore::undo`.
    Task<Result<Done>> run(int64_t id);
    [[nodiscard]] bool busy() const { return job_ != nullptr; }

  private:
    struct Job {
        std::stop_source stop;
        std::string      why;
    };
    void halt(std::string why);

    const SettingsStore & settings_;
    HistoryStore &        history_;
    Speech &              speech_;
    ModelKeeper &         models_;
    DictationControl &    dictation_;
    std::shared_ptr<Job>  job_;
    Timer                 limit_;
    Subscription          on_dictation_;
};

}  // namespace cex
