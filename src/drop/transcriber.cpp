#include "transcriber.hpp"

#include "../asr/chunks.hpp"
#include "../audio/file.hpp"
#include "../base/text.hpp"

#include <algorithm>
#include <cmath>
#include <fcntl.h>
#include <sys/stat.h>

namespace cex {
namespace {

constexpr size_t kMaxQueue = 16, kMaxDrop = 64, kMaxPath = 4'096;
constexpr size_t kLongest = size_t{ 4 * 3600 } * kSampleRate;

// One line of at most `max_bytes` bytes.
std::string short_line(std::string_view s, size_t max_bytes) {
    const std::string line = one_line(s, SIZE_MAX);
    return line.size() <= max_bytes ? line : std::string(cut(line, max_bytes - 3)) + "…";
}
std::string short_name(std::string_view path) { return short_line(file_name(path), 36); }

// Reads the next piece on another thread, while the model works on the piece before.
Later<Result<Pcm>> read_ahead(std::shared_ptr<AudioReader> audio, size_t window) {
    const Later<Result<Pcm>> piece;
    in_background([=] { piece.send(audio->next(window).transform(make_pcm)); });
    return piece;
}

// No sample is louder than three steps of a 16-bit file, so the piece has no words. Do not use `has_speech` for this: it misses
// a quiet voice in noise, and the model does not.
bool is_mute(std::span<const float> pcm) { return std::ranges::all_of(pcm, [](float v) { return std::abs(v) < 1e-4f; }); }

std::string time_left(double ms) {
    const long s = std::lround(ms / 1000);
    if (s == 0) return {};
    if (s < 60) return std::format(", ~{}s left", s);
    if (s >= 600 || s % 60 == 0) return std::format(", ~{}m left", (s + 30) / 60);
    return std::format(", ~{}m {}s left", s / 60, s % 60);
}

}  // namespace

// --- The queue --------------------------------------------------------------------------------------------------

FileTranscriber::FileTranscriber(Speech & speech, Models & models, Hooks hooks, std::string downloads)
    : speech_(speech), models_(models), hooks_(std::move(hooks)), downloads_(std::move(downloads)),
      on_speech_(speech.changed.connect([this] { wake(); })), on_models_(models.changed.connect([this] { wake(); })) {}
FileTranscriber::~FileTranscriber() { stop_work(); }

void FileTranscriber::add(std::span<const std::string> paths) {
    for (const std::string & given : paths.first(std::min(paths.size(), kMaxDrop))) {
        const auto        full = real_path(given);
        const std::string path = full.empty() ? given : full;
        if (path.size() > kMaxPath || path.contains('\n')) continue;
        if (!std::ranges::contains(kTypes, extension(path))) {
            note("Unsupported audio file (expected WAV, MP3, M4A, AAC, FLAC, CAF, AIFF, MP4, or MOV).");
        } else if ((file_ && file_->path == path) || std::ranges::contains(queue_, path)) {
            continue;
        } else if (queue_.size() == kMaxQueue) {
            note(std::format("Transcription queue is full (max {} files).", kMaxQueue));
        } else {
            const bool idle = !working();
            queue_.push_back(path);
            tried_.clear();
            note(file_ ? std::format("Queued {} ({} waiting)", short_name(path), queue_.size()) : std::format("Queued {} for transcription…", short_name(path)));
            changed();
            if (idle) start(work(stop_.get_token()));
            else wake();
        }
    }
}
void FileTranscriber::cancel() {
    if (!working()) return;
    const bool only_waited = !file_ && batch_.saved + batch_.failed == 0;
    stop_work();
    stop_ = {};
    queue_.clear();
    file_.reset();
    batch_ = {};
    wait_  = Wait::nothing;
    changed();
    note(only_waited ? "Cleared queued audio" : "Cancelled file transcription");
}
void FileTranscriber::pause(bool on) {
    paused_ = on;
    if (on) piece_.request_stop();
    else wake();
}
// The coroutines end without a look at this object.
void FileTranscriber::stop_work() {
    stop_.request_stop();
    piece_.request_stop();
    wake();
}
void FileTranscriber::wake() {
    if (const auto sleeper = std::exchange(wake_, {})) sleeper->set(true);
}

std::string FileTranscriber::status() const {
    const size_t waiting = queue_.size();
    if (wait_ != Wait::nothing) {
        const auto why = wait_ == Wait::loading ? "Waiting for model…" : wait_ == Wait::download ? "Waiting for model download…" : "No speech model — select or download one";
        return std::format("{} ({} queued)", why, waiting + (file_ ? 1 : 0));
    }
    if (!file_) return waiting == 0 ? "" : waiting == 1 ? std::format("Queued {} for transcription…", short_name(queue_[0])) : std::format("Queued {} files for transcription…", waiting);
    const auto & [path, done, pieces, run_ms] = *file_;
    const auto name = short_name(path), queued = waiting ? std::format(" ({} queued)", waiting) : "";
    if (pieces == 0) return std::format("Decoding {}…{}", name, queued);
    if (pieces == 1) return std::format("Transcribing {}…{}", name, queued);
    const auto left = done ? time_left(run_ms / static_cast<double>(done) * static_cast<double>(pieces - done)) : "";
    return std::format("Transcribing {} ({}/{}{})…{}", name, std::min(done + 1, pieces), pieces, left, queued);
}

// --- The work ---------------------------------------------------------------------------------------------------

Task<> FileTranscriber::work(std::stop_token stop) {
    while (!queue_.empty()) {
        if (!co_await turn(stop)) co_return;
        file_ = File{ .path = std::move(queue_.front()) };
        queue_.pop_front();
        changed();
        const auto result = co_await transcribe(stop);
        if (stop.stop_requested()) co_return;
        file_.reset();
        report(result);
        changed();
    }
}

// Waits for a model and for the end of a dictation. False after a cancel.
Task<bool> FileTranscriber::turn(std::stop_token stop) {
    while (!stop.stop_requested()) {
        const Wait before = std::exchange(wait_, needs());
        if (wait_ != before) changed();
        if (wait_ == Wait::nothing && !paused_) co_return true;
        co_await wake_.emplace();
    }
    co_return false;
}
FileTranscriber::Wait FileTranscriber::needs() {
    if (!speech_.model().path.empty()) return tried_.clear(), Wait::nothing;  // Also while another model starts.
    const Model * model = models_.selected();
    if (speech_.state() != Speech::State::loading && model && model->path != tried_) tried_ = model->path, hooks_.load_model();
    if (speech_.state() == Speech::State::loading) return Wait::loading;
    const auto & download = models_.current();
    return download && download->id != cleanup_offer().id && download->phase != Download::Phase::failed ? Wait::download : Wait::model;
}

// The text for the user, or what went wrong.
Task<Result<std::string>> FileTranscriber::transcribe(std::stop_token stop) {
    const std::string path = file_->path, name = short_name(path), downloads = downloads_;
    const auto        cancelled = std::unexpected(kCancelled), damaged = fail("Could not decode audio file {}", name);
    co_await background();
    auto file = AudioReader::open(path);
    co_await main_thread();
    if (stop.stop_requested()) co_return cancelled;
    if (!file) co_return damaged;

    const auto               audio = std::make_shared<AudioReader>(std::move(*file));
    std::vector<std::string> texts;
    size_t                   read = 0, window = piece_window(speech_.info());
    auto                     next = read_ahead(audio, window);
    for (bool last = false; !last;) {
        const Result<Pcm> piece = co_await next;
        if (stop.stop_requested()) co_return cancelled;
        if (!piece) co_return damaged;
        if ((*piece)->empty()) co_return fail("No audio samples found in {}", name);
        read += (*piece)->size();
        if (std::max(read, audio->size()) > kLongest) co_return fail("{} is too long for file transcription (max 4 hours)", name);

        last               = audio->at_end();
        const size_t usual = window / 15 * 14, rest = last ? 0 : std::max(audio->size(), read + 1) - read;
        file_->pieces = file_->done + 1 + (rest + usual - 1) / usual;
        changed();
        window = piece_window(speech_.info());
        if (!last) next = read_ahead(audio, window);

        Result<Transcript> t;
        if (!is_mute(**piece)) t = cancelled;
        while (!t && t.error() == kCancelled) {  // Again after a pause.
            if (!co_await turn(stop)) co_return cancelled;
            piece_ = {};
            t      = co_await speech_.transcribe(*piece, hooks_.options(), piece_.get_token());
            if (stop.stop_requested()) co_return cancelled;
        }
        if (!t) co_return fail("Could not transcribe {}: {}", name, short_line(t.error().message, 60));
        texts.push_back(std::move(t->text));
        ++file_->done;
        file_->run_ms += t->run_ms;
    }

    const std::string text = join_pieces(texts);
    co_await background();
    const auto saved = save_transcript(path, text, downloads);
    co_await main_thread();
    if (!saved) co_return fail("Could not save transcript for {}", name);
    co_return std::format("Saved {}transcript {}{}{}", text.empty() ? "empty " : "", short_line(file_name(saved->path), 44), saved->in_downloads ? " in Downloads" : "",
                          text.empty() ? " (no speech detected)" : "");
}

// More than one file gets one message at the end.
void FileTranscriber::report(const Result<std::string> & result) {
    std::string message = result ? *result : result.error().message;
    if (result) ++batch_.saved;
    else ++batch_.failed, batch_.error = message;
    if (queue_.empty()) {
        const auto [saved, failed, error] = std::exchange(batch_, {});
        if (saved + failed > 1) message = std::format("Transcribed {} file(s){}", saved, failed ? std::format(" ({} failed: {})", failed, error) : "");
    }
    note(message);
}

// --- The text file ----------------------------------------------------------------------------------------------

namespace {
bool is_temporary(const std::string & path) {
    const std::string folder = environment("TMPDIR");
    return std::ranges::any_of(std::array<std::string_view, 5>{ "/tmp/", "/private/tmp/", "/var/folders/", "/private/var/folders/", folder }, [&](auto p) { return !p.empty() && path.starts_with(p); });
}
// Never replaces a file, and never follows a link.
std::string write_new(const std::string & folder, std::string_view name, std::string_view text) {
    for (int i = 1; i < 1000; ++i) {
        const std::string path = std::format("{}/{}{}.txt", folder, name, i == 1 ? "" : std::format(" {}", i));
        const Fd          file(::open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0644));
        if (file && write_all(file.fd, text.data(), text.size(), 0)) return path;
        if (file) remove_file(path);
        if (file || errno != EEXIST) break;
    }
    return {};
}
}  // namespace

std::optional<SavedTranscript> save_transcript(const std::string & source, std::string_view text, const std::string & downloads) {
    const std::string file = file_name(source), line = std::format("{}\n", text);
    const size_t      dot  = file.rfind('.');
    auto              name = trim(dot == 0 ? file : std::string_view(file).substr(0, dot));
    if (name.empty() || name == "." || name == "..") name = "transcript";
    if (!is_temporary(source))
        if (auto path = write_new(folder_of(source), name, line); !path.empty()) return SavedTranscript{ std::move(path) };
    if (auto path = write_new(downloads, name, line); !path.empty()) return SavedTranscript{ std::move(path), true };
    return {};
}

}  // namespace cex
