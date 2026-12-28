#include "narration.hpp"

#include "../asr/chunks.hpp"
#include "../audio/pauses.hpp"
#include "keyframes.hpp"

namespace cex::annotate {
namespace {

constexpr int64_t kSilentGap = 1500;                 // A longer time without audio means that the microphone was away.
constexpr auto    kPieceTime = std::chrono::seconds(25);

}  // namespace

void Narration::add(std::span<const float> pcm, int64_t now_ms) {
    const int64_t begin = now_ms - samples_to_ms(pcm.size());
    if (pcm_.empty()) start_ms_ = std::clamp<int64_t>(begin, 0, samples_to_ms(kMaxSamples));
    else if (begin - end_ms() > kSilentGap) pcm_.resize(std::min(kMaxSamples, ms_to_samples(begin - start_ms_)));
    pcm_.append_range(pcm.first(std::min(pcm.size(), kMaxSamples - pcm_.size())));
}

int64_t Narration::stopped_at(int64_t duration_ms) const {
    const bool stopped = pcm_.size() == kMaxSamples || duration_ms - end_ms() > kSilentGap;
    return !pcm_.empty() && stopped && end_ms() < duration_ms ? end_ms() : 0;
}

Result<> Narration::write(const std::string & path) const {
    const std::vector<float> silence(ms_to_samples(start_ms_));
    auto                     file = WavWriter::create(path);
    if (!file) return std::unexpected(file.error());
    return file->add(silence).and_then([&] { return file->add(pcm_); });
}

void add_piece(Transcript & t, const cex::Transcript & heard, int64_t t0, int64_t duration_ms) {
    const std::string_view text = trim(heard.text);
    if (text.empty()) return;
    std::vector<Words> words;
    for (const SpokenWord & w : heard.words) {  // Models can give times that go back.
        const Words before = !words.empty() ? words.back() : !t.words.empty() ? t.words.back() : Words{};
        const int64_t start = std::max(t0 + w.start_ms, before.t0);
        words.push_back({ start, std::max({ t0 + w.end_ms, start, before.t1 }), std::string(trim(w.text)) });
    }
    Transcript piece = words.empty() ? spread_words(text, t0, t0 + duration_ms) : Transcript{ .segments = segments_of(words), .words = std::move(words) };
    (t.text += t.text.empty() ? "" : " ") += text;
    t.estimated = t.estimated || piece.estimated;
    t.words.append_range(std::move(piece.words)), t.segments.append_range(std::move(piece.segments));
}

Task<std::optional<Transcript>> transcribe(Speech & speech, Pcm audio, int64_t start_ms, SpeechOptions options, std::stop_token stop) {
    Transcript out;
    options.word_times = true;
    if (speech.state() == Speech::State::empty || speech.state() == Speech::State::failed) co_return std::nullopt;
    for (const auto part : split_audio(*audio, piece_window(speech.info()))) {
        if (!has_speech(part)) continue;
        std::stop_source         limit;
        const std::stop_callback cancelled(stop, [&] { limit.request_stop(); });
        const auto               late  = Timer::once(kPieceTime, [&] { limit.request_stop(); });
        const auto               heard = co_await speech.transcribe(std::make_shared<const std::vector<float>>(part.begin(), part.end()), options, limit.get_token());
        if (stop.stop_requested()) co_return std::nullopt;
        if (heard) add_piece(out, *heard, start_ms + samples_to_ms(static_cast<size_t>(part.data() - audio->data())), samples_to_ms(part.size()));
    }
    co_return out.text.empty() ? std::nullopt : std::optional(std::move(out));
}

}  // namespace cex::annotate
