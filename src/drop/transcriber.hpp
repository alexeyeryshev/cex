// Transcribes audio and video files: "talk.m4a" gives "talk.txt" in the same folder. Main thread only.
//
//     FileTranscriber files(speech, models, { .load_model = [&] { ... }, .options = [&] { ... } });
//     files.add(paths);           // From a drop on the window, or from a panel.
//     draw(files.status());       // "Transcribing talk.m4a (2/3, ~10s left)…", next to a button for `files.cancel()`.
//     files.pause(true);          // A dictation starts. It needs the model now.
//
// The files wait in a queue. The work goes on after a signal of the model or after `pause(false)`, so no timer runs.
#pragma once
#include "../asr/speech.hpp"
#include "../base/paths.hpp"
#include "../models/models.hpp"

#include <deque>

namespace cex {

class FileTranscriber : NoCopy {
  public:
    struct Hooks {
        Fn<void()>          load_model;  // Starts the selected model again. The app frees it after some idle time.
        Fn<SpeechOptions()> options;     // The language and the vocabulary.
    };
    static constexpr std::string_view kTypes[] = { "wav", "mp3", "m4a", "aac", "flac", "caf", "aiff", "aif", "mp4", "mov" };

    FileTranscriber(Speech & speech, Models & models, Hooks hooks, std::string downloads = home_path("Downloads"));
    ~FileTranscriber();

    void add(std::span<const std::string> paths);
    void cancel();
    // The piece that runs stops, and it starts again after the pause.
    void pause(bool on);
    [[nodiscard]] bool        working() const { return file_ || !queue_.empty(); }  // Keep the model in memory.
    [[nodiscard]] std::string status() const;                                       // Empty without work.

    Signal<>                    changed;  // The status is different.
    Signal<const std::string &> note;     // "Saved transcript talk.txt", or what went wrong.

  private:
    enum class Wait : uint8_t { nothing, loading, download, model };
    struct File {
        std::string path;
        size_t      done = 0, pieces = 0;  // `pieces` is an estimate, because a piece ends at a quiet place.
        double      run_ms = 0;            // Of the finished pieces.
    };
    Task<>                    work(std::stop_token stop);
    Task<Result<std::string>> transcribe(std::stop_token stop);
    Task<bool>                turn(std::stop_token stop);
    Wait                      needs();
    void                      wake();
    void                      stop_work();
    void                      report(const Result<std::string> & result);

    Speech &                   speech_;
    Models &                   models_;
    Hooks                      hooks_;
    std::string                downloads_;
    std::deque<std::string>    queue_;
    std::optional<File>        file_;  // The file that is not in the queue now.
    Wait                       wait_   = Wait::nothing;
    bool                       paused_ = false;
    std::string                tried_;  // The model that did not start.
    std::stop_source           stop_, piece_;
    std::optional<Later<bool>> wake_;
    struct {
        int         saved = 0, failed = 0;
        std::string error;
    }                          batch_;  // The files since the queue was empty.
    Subscription               on_speech_, on_models_;
};

struct SavedTranscript {
    std::string path;
    bool        in_downloads = false;
};
// Writes a new file next to the source: "talk.txt", or "talk 2.txt" if there is one. If this is not possible, or if the
// source is a temporary file, the text goes to the folder `downloads`.
std::optional<SavedTranscript> save_transcript(const std::string & source, std::string_view text, const std::string & downloads);

}  // namespace cex
