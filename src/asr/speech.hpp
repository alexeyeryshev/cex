// Speech recognition with one model.
//
// All functions run on the main thread, and all results arrive there. The work runs on a thread of its own, one job after
// the other. Split long audio into parts and wait for each part, so that a dictation can run between two parts of a
// meeting (chunks.hpp).
//
//     auto t = co_await speech.transcribe(pcm, options, stop.get_token());
//     if (t) show(t->text);
#pragma once
#include "../base/async.hpp"
#include "../base/signal.hpp"
#include "engine.hpp"

namespace cex {

class Speech : NoCopy {
  public:
    // ready: a model works. loading: a new model starts, and the old one works until then.
    enum class State : uint8_t { empty, loading, ready, failed };

    using Library = Result<const EngineLibrary *> (*)();
    explicit Speech(Library library = EngineLibrary::load);  // The tests give another library.
    ~Speech();

    // Replaces the model. Without an old model, jobs wait for the new one. If the new one fails, the old one stays.
    void load(LoadOptions model);
    void unload();
    [[nodiscard]] State               state() const { return state_; }
    [[nodiscard]] const LoadOptions & model() const { return model_; }    // The path is empty if no model works.
    [[nodiscard]] const LoadOptions & next() const { return next_; }      // The model that starts now.
    [[nodiscard]] const SpeechInfo &  info() const { return info_; }      // Of `model()`.
    [[nodiscard]] const std::string & error() const { return error_; }    // Why the last model did not start.

    Signal<> changed;  // The state changed.

    // While the result lives, the model stays the same: a dictation has one model from its start to its end.
    [[nodiscard]] std::shared_ptr<void> hold();
    // Audio will come soon. After some idle time the model is not in the memory of the GPU, and perhaps not in the memory
    // of the Mac. This brings it back.
    void warm_up();

    // The result is the error `kCancelled` after a request to stop. The first `before` samples are not in the piece, but they can
    // help the model (piece.hpp).
    Task<Result<Transcript>> transcribe(Pcm pcm, SpeechOptions options = {}, std::stop_token stop = {}, size_t before = 0);

  private:
    struct Worker;

  public:
    // The live text of a recording. The destructor cancels it. A model has one stream: a new one ends the old one.
    class Stream : NoCopy {
      public:
        ~Stream();
        void                     feed(std::span<const float> pcm);
        Task<Result<Transcript>> finish();

      private:
        friend class Speech;
        struct State;
        std::shared_ptr<Worker> worker_;
        std::shared_ptr<State>  state_;
    };
    // `text` gets the whole text after each change.
    std::unique_ptr<Stream> stream(SpeechOptions options, Fn<void(const std::string & text)> text);

  private:
    void set(State s, std::string error = {});
    void install();

    Library                     library_;
    std::shared_ptr<Worker>     worker_;
    State                       state_ = State::empty;
    LoadOptions                 model_, next_;
    SpeechInfo                  info_, next_info_;
    std::string                 error_;
    std::unique_ptr<Recognizer> ready_;  // Waits for the end of the holds.
    int                         holds_ = 0;
    uint64_t                    last_load_ = 0;
    Alive                       alive_;
    SerialQueue                 loader_{ "local.cex.speech.load", Qos::user };  // Last, so that it stops first.
};

// Removes what the engine does not accept: empty and damaged words, the same word two times, more than 512 words or
// 1,024 spellings, spellings of one character, and the language "auto".
SpeechOptions checked(SpeechOptions options);

}  // namespace cex
