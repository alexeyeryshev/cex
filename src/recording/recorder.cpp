#include "recorder.hpp"

#include "../base/log.hpp"

namespace cex {
namespace {

constexpr size_t kMaxEvents = 2048;

std::chrono::milliseconds milliseconds(rec::Nanos t) { return std::chrono::duration_cast<std::chrono::milliseconds>(t); }
void                      run(Task<> task) { start(std::move(task)); }

}  // namespace

// The main thread and the coroutine own this. The thread of the stream uses only the movie, which is safe on all threads.
struct ScreenRecorder::Session : NoCopy {
    RecordingTarget                   target;
    RecordingOptions                  options;
    std::string                       path;
    std::unique_ptr<rec::MovieWriter> movie;
    std::unique_ptr<rec::Stream>      stream;
    rec::Layers                       layers;
    ui::Rect                          area;
    Subscription                      input;
    rec::Nanos                        requested = rec::host_now();
    bool                              cancelled = false;
    Later<std::optional<Error>>       end;  // Someone stops the recording, or it cannot continue.

    void note(rec::LayerEvent e) {
        if (layers.events.size() >= kMaxEvents || (e.kind != rec::LayerEvent::Kind::key && !area.contains(e.at))) return;
        e.time = std::chrono::duration<double>(movie->time(rec::host_now())).count();
        e.at   = e.at - ui::Point{ area.x, area.y };
        layers.events.push_back(std::move(e));
    }
    // Completes the movie. This waits, so it runs on a worker thread.
    Result<> close() {
        stream->stop();
        if (cancelled || !movie) return {};
        if (auto saved = movie->finish(); !saved) return saved;
        if (layers.clicks || layers.shortcuts)
            if (const auto saved = rec::save_layers(path, layers); !saved) log("recording: {}", saved.error().message);
        return {};
    }
};

ScreenRecorder::ScreenRecorder(RecorderSystem system) : system_(std::move(system)) {}
ScreenRecorder::~ScreenRecorder() { cancel(); }

void ScreenRecorder::set(State state) {
    if (std::exchange(state_, state) != state) changed();
}

bool ScreenRecorder::start(const RecordingTarget & target, const RecordingOptions & options, const std::string & path) {
    if (active()) return false;
    session_          = std::make_shared<Session>();
    session_->target  = target;
    session_->options = options;
    session_->path    = path;
    session_->stream  = system_.stream();
    if (options.frame_rate != 24 && options.frame_rate != 60) session_->options.frame_rate = 30;
    set(State::starting);
    run(record(session_));
    return true;
}

// The life of a recording. After a cancel, the recorder does not wait for this.
Task<> ScreenRecorder::record(std::shared_ptr<Session> s) {
    const auto mine   = [this, s, alive = alive_.weak()] { return !alive.expired() && session_ == s; };
    Result<>   result = co_await begin(s);
    if (result && mine()) {
        watch();
        s->stream->show_windows();  // For those that opened during the start.
        set(State::recording);
    }
    const std::optional<Error> why = result ? co_await s->end : std::nullopt;
    if (why) log("recording: {}", why->message);
    s->input.stop();
    if (mine()) set(State::stopping);

    co_await background();
    const auto first = s->movie ? s->movie->first_frame() : std::nullopt;
    if (const auto closed = s->close(); result && !closed) result = why ? std::unexpected(*why) : closed;
    if (s->cancelled) co_return;  // This thread frees the movie, because that waits for the encoder.

    co_await main_thread();
    if (!mine()) co_return;
    if (first) first_frame_delay_ = milliseconds(*first - s->requested);
    session_.reset();
    set(State::idle);
    if (result) finished(s->path);
    else failed(result.error().message);
}

Task<Result<>> ScreenRecorder::begin(std::shared_ptr<Session> s) {
    const auto source = co_await s->stream->find(s->target, s->options);
    if (!source) co_return std::unexpected(source.error());
    RecordingOptions & o = s->options;
    o.microphone         = source->microphone;
    s->area              = source->area;
    s->layers.size       = s->area.size();
    const rec::Pixels size = rec::playable_size(rec::fit_size(source->size, o.max_height), o.codec);
    if (size.w == 0) co_return fail("Computed output dimensions are empty");
    if (s->cancelled) co_return Result<>();  // The folder of the movie does not exist any more.

    co_await background();  // The start of the encoder takes about 100 ms.
    auto movie = rec::MovieWriter::create(s->path, { .size = size, .frame_rate = o.frame_rate, .codec = o.codec, .quality = o.quality, .system_audio = o.system_audio, .microphone = o.microphone });
    co_await main_thread();
    if (!movie) co_return std::unexpected(movie.error());
    s->movie = std::move(*movie);
    if (s->cancelled) co_return Result<>();

    const std::weak_ptr<Session> weak = s;  // The session owns the stream.
    co_return co_await s->stream->start(
        o, size,
        [weak](Track track, CMSampleBufferRef sample) {
            const auto live = weak.lock();
            if (!live) return;
            if (const auto added = live->movie->add(track, sample); !added) live->end.send(added.error());
        },
        [weak](Error error) {
            if (const auto live = weak.lock()) live->end.send(std::move(error));
        });
}

void ScreenRecorder::watch() {
    const auto & s = session_;
    s->layers.clicks |= s->options.clicks, s->layers.shortcuts |= s->options.shortcuts;
    s->input = system_.input(s->options.clicks, s->options.shortcuts, [session = s.get()](rec::LayerEvent e) { session->note(std::move(e)); });
}

bool ScreenRecorder::pause() {
    if (state_ != State::recording) return false;
    session_->movie->pause(rec::host_now());
    session_->input.stop();
    set(State::paused);
    return true;
}
bool ScreenRecorder::resume() {
    if (state_ != State::paused) return false;
    session_->movie->resume(rec::host_now());
    watch();
    set(State::recording);
    return true;
}
bool ScreenRecorder::stop() {
    if (state_ == State::starting) return cancel();
    if (state_ != State::recording && state_ != State::paused) return false;
    session_->movie->pause(rec::host_now());  // The movie takes no more frames, and its last frame stays until now.
    session_->end.set({});
    return true;
}
bool ScreenRecorder::cancel() {
    if (state_ == State::idle || state_ == State::stopping) return false;
    const auto s = std::exchange(session_, nullptr);
    s->cancelled = true;
    s->end.set({});
    set(State::idle);
    return true;
}

std::chrono::milliseconds ScreenRecorder::elapsed() const { return session_ && session_->movie ? milliseconds(session_->movie->time(rec::host_now())) : std::chrono::milliseconds{}; }
float                     ScreenRecorder::level(Track track) const { return session_ && session_->movie ? session_->movie->level(track) : 0; }
void                      ScreenRecorder::mute(Track track, bool on) {
    if (session_ && session_->movie) session_->movie->mute(track, on);
}
void ScreenRecorder::show_windows() {
    if (state_ == State::recording || state_ == State::paused) session_->stream->show_windows();
}
void ScreenRecorder::set_layers(bool clicks, bool shortcuts) {
    if (!session_) return;
    session_->options.clicks = clicks, session_->options.shortcuts = shortcuts;
    if (state_ == State::recording) watch();
}

}  // namespace cex
