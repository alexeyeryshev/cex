#include "speech.hpp"

#include "../base/log.hpp"
#include "../base/text.hpp"

#include <algorithm>
#include <atomic>
#include <mutex>

namespace cex {
namespace {

constexpr size_t kMaxTerms = 512, kMaxSounds = 1'024, kMaxLanguage = 15;

// The end of a sentence needs some silence, and a model invents words for a very short clip.
constexpr size_t kShortestClip = 24'000, kEndSilence = 6'400;
std::vector<float> with_silence(std::span<const float> pcm) {
    std::vector<float> out;
    out.reserve(std::max(pcm.size(), kShortestClip) + kEndSilence);
    out.append_range(pcm);
    out.resize(out.capacity());
    return out;
}

}  // namespace

SpeechOptions checked(SpeechOptions o) {
    const auto valid = [](std::string_view s) { return valid_utf8(s) && !s.contains('\0'); };
    if (o.language == "auto" || !valid(o.language)) o.language.clear();
    o.language = cut(o.language, kMaxLanguage);
    std::vector<SpeechTerm> terms;
    size_t                  sounds = 0;
    for (auto & t : o.vocabulary) {
        const auto text = trim(t.text);
        if (text.empty() || !valid(text)) continue;
        auto at = std::ranges::find_if(terms, [&](const auto & x) { return equal_ascii(x.text, text); });
        if (at == terms.end()) {
            if (terms.size() == kMaxTerms) continue;
            at = terms.insert(at, { .text = std::string(text) });
        }
        at->from_screen |= t.from_screen;
        for (const auto & s : t.sounds_like) {
            const auto sound = trim(s);
            if (sounds < kMaxSounds && valid(sound) && count_chars(sound) >= 2) at->sounds_like.emplace_back(sound), ++sounds;
        }
    }
    o.vocabulary = std::move(terms);
    return o;
}

constexpr const char * kNoModel = "No speech model installed";

// Only functions on the queue use the recognizer. They hold a plain pointer to this object: its destructor waits for them.
struct Speech::Worker {
    std::unique_ptr<Recognizer> recognizer;
    std::string                 error  = kNoModel;
    const void *                stream = nullptr;  // The stream that the recognizer works on.
    std::atomic<uint64_t>       last_load{ 0 };
    SerialQueue                 queue{ "local.cex.speech", Qos::interactive };  // Last, so that it stops first.

    void use(std::unique_ptr<Recognizer> r, std::string why = {}) {
        recognizer = std::move(r);
        error      = std::move(why);
        stream     = nullptr;
    }
};

Speech::Speech(Library library) : library_(library), worker_(std::make_shared<Worker>()) {}
Speech::~Speech() { worker_->last_load = ++last_load_; }

void Speech::set(State s, std::string error) {
    state_ = s;
    error_ = std::move(error);
    changed();
}

void Speech::load(LoadOptions model) {
    if (state_ == State::loading ? next_ == model : state_ == State::ready && model_ == model) return;
    next_                = std::move(model);
    ready_               = {};
    worker_->last_load   = ++last_load_;
    const bool     first = model_.path.empty();
    // If no model works now, the jobs wait in the queue behind this one.
    (first ? worker_->queue : loader_).run([this, w = worker_.get(), alive = alive_.weak(), library = library_, model = next_, id = last_load_, first] {
        if (w->last_load != id) return;  // A newer request replaced this one.
        if (first) w->use(nullptr);      // Frees a model that nobody waits for.
        const auto                          start = Clock::now();
        const auto                          l     = library();
        Result<std::unique_ptr<Recognizer>> r     = l ? (*l)->open(model) : std::unexpected(l.error());
        const SpeechInfo                    info  = r ? (*r)->info() : SpeechInfo{};
        const std::string                   error = r ? "" : r.error().message;
        log("speech model: {} in {:.0f} ms", r ? "ready" : error, ms_since(start));
        std::unique_ptr<Recognizer> recognizer = r ? std::move(*r) : nullptr;
        if (first) w->use(std::move(recognizer), error);
        on_main([this, alive, id, first, info, error, recognizer = std::move(recognizer)]() mutable {
            if (alive.expired() || id != last_load_) return;
            if (!error.empty()) {
                next_ = {};
                return set(first ? State::failed : State::ready, error);
            }
            next_info_ = std::move(info);
            ready_     = std::move(recognizer);
            if (first || !holds_) install();
        });
    });
    set(State::loading);
}
void Speech::install() {
    if (ready_) worker_->queue.run([w = worker_.get(), r = std::move(ready_)]() mutable { w->use(std::move(r)); });
    model_ = std::exchange(next_, {});
    info_  = std::exchange(next_info_, {});
    set(State::ready);
}
void Speech::unload() {
    if (state_ == State::empty) return;
    worker_->last_load = ++last_load_;
    worker_->queue.run([w = worker_.get()] { w->use(nullptr, kNoModel); });
    ready_ = {};
    model_ = next_ = {};
    info_          = {};
    set(State::empty);
}

std::shared_ptr<void> Speech::hold() {
    ++holds_;
    return { this, [this, alive = alive_.weak()](void *) {
                if (!alive.expired() && --holds_ == 0 && ready_) install();
            } };
}

void Speech::warm_up() {
    worker_->queue.run([w = worker_.get()] {
        if (w->recognizer) (void) w->recognizer->run(with_silence({}), {}, {});
    });
}

Task<Result<Transcript>> Speech::transcribe(Pcm pcm, SpeechOptions options, std::stop_token stop) {
    const auto worker = worker_;
    co_await on(worker->queue);
    Result<Transcript> t = std::unexpected(kCancelled);
    if (!worker->recognizer) t = fail("{}", worker->error);
    else if (!stop.stop_requested()) t = worker->recognizer->run(with_silence(*pcm), checked(std::move(options)), stop);
    co_await main_thread();
    // A request to stop can arrive after the last look of the engine.
    if (stop.stop_requested()) co_return std::unexpected(kCancelled);
    co_return t;
}

struct Speech::Stream::State {
    Worker *                      worker;
    std::stop_source              stop;
    Fn<void(const std::string &)> changed;  // Main thread.
    std::mutex                    lock;
    std::vector<float>            waiting;  // Audio that the engine did not take yet.
    bool                          queued = false;
    std::optional<Error>          error;    // Queue only.

    // Queue only. After an error, the stream does nothing more.
    bool works() {
        if (!error && stop.stop_requested()) error = kCancelled;
        if (!error && worker->stream != this) error = Error{ worker->recognizer ? "another stream or another model replaced this one" : worker->error };
        return !error;
    }
    void end() {
        if (worker->stream != this) return;
        worker->recognizer->reset();
        worker->stream = nullptr;
    }
};

std::unique_ptr<Speech::Stream> Speech::stream(SpeechOptions options, Fn<void(const std::string &)> text) {
    auto stream             = std::make_unique<Stream>();
    stream->worker_         = worker_;
    stream->state_          = std::make_shared<Stream::State>();
    stream->state_->worker  = worker_.get();
    stream->state_->changed = std::move(text);
    worker_->queue.run([s = stream->state_, options = std::move(options)] {
        if (s->worker->recognizer) s->worker->stream = s.get();
        if (!s->works()) return;
        if (auto begun = s->worker->recognizer->begin(checked(options)); !begun) s->error = begun.error();
    });
    return stream;
}
Speech::Stream::~Stream() {
    state_->changed = {};
    state_->stop.request_stop();
    worker_->queue.run([s = state_] { s->end(); });
}
void Speech::Stream::feed(std::span<const float> pcm) {
    const std::lock_guard guard(state_->lock);
    state_->waiting.append_range(pcm);
    // While the engine is busy, the audio collects, and the next job takes all of it.
    if (std::exchange(state_->queued, true)) return;
    worker_->queue.run([s = state_] {
        std::vector<float> audio;
        {
            const std::lock_guard g(s->lock);
            audio.swap(s->waiting);
            s->queued = false;
        }
        if (!s->works()) return;
        auto text = s->worker->recognizer->feed(audio, s->stop.get_token());
        if (!text) s->error = text.error();
        else if (*text) on_main([s, t = std::move(**text)] {
            if (s->changed) s->changed(t);
        });
    });
}
Task<Result<Transcript>> Speech::Stream::finish() {
    const auto s      = state_;
    const auto worker = worker_;
    co_await on(worker->queue);
    Result<Transcript> t = s->works() ? worker->recognizer->finish(s->stop.get_token()) : std::unexpected(*s->error);
    s->end();
    co_await main_thread();
    if (s->stop.stop_requested()) co_return std::unexpected(kCancelled);
    co_return t;
}

}  // namespace cex
