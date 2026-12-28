#include "retranscriber.hpp"

#include "../asr/chunks.hpp"
#include "../audio/file.hpp"
#include "../text/pipeline.hpp"

namespace cex {

Retranscriber::Retranscriber(const SettingsStore & settings, HistoryStore & history, Speech & speech, ModelKeeper & models, DictationControl & dictation)
    : settings_(settings), history_(history), speech_(speech), models_(models), dictation_(dictation), on_dictation_(dictation.take_changed.connect([this] {
          if (dictation_.take().active()) halt("interrupted by dictation");
      })) {}

void Retranscriber::halt(std::string why) {
    limit_.stop();
    if (!job_) return;
    job_->why = std::move(why);
    std::exchange(job_, {})->stop.request_stop();
}

Task<Result<Retranscriber::Done>> Retranscriber::run(int64_t id) {
    const auto history = history_.open();
    const auto entry   = history ? history->get(id) : std::nullopt;
    if (!entry) co_return fail("not found");
    const std::string path = history_.recording(*entry);
    if (path.empty()) co_return fail("no audio archived for #{}", id);
    const auto use = models_.use();
    if (busy() || dictation_.take().active() || speech_.state() == Speech::State::empty) co_return fail("busy or model unavailable");

    // After each wait, `job` tells if this work still goes on. If not, this object can be gone.
    const auto job = job_ = std::make_shared<Job>();
    limit_         = Timer::once(30s, [this] { halt("timed out"); });
    co_await background();
    auto pcm = read_audio(path);
    co_await main_thread();
    if (job->stop.stop_requested()) co_return fail("asr: {}", job->why);
    if (!pcm) co_return halt("no audio"), fail("failed to decode archived wav");

    const std::string file = models_.file();
    const auto        t    = co_await transcribe_long(speech_, std::make_shared<const std::vector<float>>(std::move(*pcm)), models_.options(), job->stop.get_token());
    if (job->stop.stop_requested()) co_return fail("asr: {}", job->why);
    halt("complete");
    if (!t) co_return fail("asr: {}", t.error().message);

    Done done{ plain_transcript(t->text, *settings_), static_cast<uint32_t>(t->run_ms) };
    if (!history_.retranscribed(id, { .text = done.text, .raw = t->text, .model = file, .asr_ms = done.ms })) co_return fail("could not update transcript");
    co_return done;
}

}  // namespace cex
