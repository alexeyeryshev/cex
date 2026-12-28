// Records a screen, a window, or an area into an MP4 file.
//
//   ScreenRecorder recorder;
//   done = recorder.finished.connect([](const std::string & path) { ... });
//   recorder.start({ .area = { 100, 100, 800, 600 } }, { .system_audio = true }, path);
//   recorder.pause();
//   recorder.stop();
//
// Main thread only.
#pragma once
#include "stream.hpp"

namespace cex {

// What the recorder needs from macOS. A test replaces it.
struct RecorderSystem {
    Fn<std::unique_ptr<rec::Stream>()>                             stream = rec::screen_stream;
    Fn<Subscription(bool, bool, Fn<void(rec::LayerEvent)>)>        input  = rec::watch_input;
};

class ScreenRecorder : NoCopy {
  public:
    enum class State : uint8_t { idle, starting, recording, paused, stopping };
    using Track = rec::Track;

    explicit ScreenRecorder(RecorderSystem system = {});
    ~ScreenRecorder();  // Deletes a recording that runs.

    // False if a recording runs. The new one starts after some time: `changed` tells when.
    bool start(const RecordingTarget & target, const RecordingOptions & options, const std::string & path);
    bool pause();
    bool resume();
    bool stop();    // The movie is complete when `finished` runs. Before the first frame, this is a cancel.
    bool cancel();  // Deletes the movie.

    [[nodiscard]] State                     state() const { return state_; }
    [[nodiscard]] bool                      active() const { return state_ != State::idle; }
    [[nodiscard]] std::chrono::milliseconds elapsed() const;  // Without the pauses.
    // From the call of `start` to the first frame. Sound from another source needs this to match the movie.
    [[nodiscard]] std::chrono::milliseconds first_frame_delay() const { return first_frame_delay_; }
    [[nodiscard]] float                     level(Track track) const;  // The loudness, from 0 to 1.
    void                                    mute(Track track, bool on);
    void                                    set_layers(bool clicks, bool shortcuts);  // Also during a recording.
    void                                    show_windows();  // The camera or the tools for drawing opened. The movie shows only these windows of Cex.

    Signal<>                    changed;   // The state is different.
    Signal<const std::string &> finished;  // The path of the movie.
    Signal<const std::string &> failed;    // Why there is no movie.

  private:
    struct Session;
    Task<>                record(std::shared_ptr<Session> s);
    static Task<Result<>> begin(std::shared_ptr<Session> s);
    void                  watch();
    void                  set(State state);

    RecorderSystem            system_;
    State                     state_ = State::idle;
    std::shared_ptr<Session>  session_;
    std::chrono::milliseconds first_frame_delay_{};
    Alive                     alive_;
};

}  // namespace cex
