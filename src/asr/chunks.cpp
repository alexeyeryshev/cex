#include "chunks.hpp"

#include "../audio/file.hpp"
#include "../audio/pauses.hpp"
#include "../base/log.hpp"
#include "../base/text.hpp"

#include <algorithm>
#include <ranges>

namespace cex {
namespace {

// The letters, because a language without spaces has no words to count. Something short counts as its word: "5" as "five", and "$"
// as "dollars". A character of Chinese, Japanese, or Korean is a syllable.
size_t count_letters(std::string_view s) {
    constexpr std::u32string_view kSigns = U"$€£¥%";
    size_t                        n      = 0;
    for (size_t i = 0; i < s.size();) {
        const char32_t c = next_char(s, i);
        if (c < 0x80 && is_digit(static_cast<char>(c))) n += 4;
        else if (kSigns.contains(c)) n += 7;
        else if (is_letter(c)) n += (c >= 0x3040 && c < 0xA000) || (c >= 0xAC00 && c < 0xD7A4) ? 3 : 1;
    }
    return n;
}
constexpr size_t kSentence = 12;  // Letters. For noise alone, a model invents less, such as "Yeah."

// The user sees the live words. In 750 recordings, the live words never had more than four letters more than the final text of the
// same model, and most often they had less. So if the text has clearly less, the model missed words.
bool misses_words(size_t got, size_t seen) { return seen > got + 3 + got / 20; }

// A question mark at the end of a piece can be wrong, because the model did not hear the rest of the sentence.
bool asks_before_the_end(std::span<const std::string> texts) {
    return texts.size() > 1 && std::ranges::any_of(texts.first(texts.size() - 1), ends_with_question);
}

struct Piece {
    enum class Source : uint8_t { same, other_model, other_sound };
    size_t                            begin = 0, end = 0;
    std::string                       draft;                   // The live words, until the result is here.
    Source                            source = Source::same;  // Of the live words.
    std::stop_source                  stop;
    std::optional<Result<Transcript>> result;

    [[nodiscard]] const std::string & text() const { return result && *result ? (*result)->text : draft; }
    // If the model missed so many words, the live words are the better text.
    [[nodiscard]] bool misses(size_t got, size_t seen) const {
        return source == Source::same ? misses_words(got, seen) : source == Source::other_model && misses_words(2 * got, seen);
    }
};

using Pieces = std::vector<std::shared_ptr<Piece>>;

std::vector<std::string> texts_of(const Pieces & pieces) {
    return pieces | std::views::transform([](const auto & p) { return p->text(); }) | std::ranges::to<std::vector>();
}
// The first error, or the whole text.
Result<Transcript> join(const Pieces & pieces) {
    Transcript t;
    for (const auto & p : pieces) {
        if (!*p->result) return *p->result;
        append(t, **p->result, samples_to_ms(p->begin));
    }
    return t;
}

Pcm copy(std::span<const float> pcm) { return std::make_shared<std::vector<float>>(pcm.begin(), pcm.end()); }

// Gets the result of a piece. `sound(begin, end)` copies the samples.
template <class Sound> Task<> transcribe(Speech & speech, std::shared_ptr<Piece> p, Sound sound, SpeechOptions options, std::stop_token stop) {
    const size_t before = std::min(p->begin, ms_to_samples(8'000));
    const Pcm    pcm    = sound(p->begin - before, p->end);
    auto         t      = co_await speech.transcribe(pcm, options, stop, before);
    // An error of the engine can be a single event, for example after the Mac slept. So each piece has a second chance.
    if (!t && t.error() != kCancelled) t = co_await speech.transcribe(pcm, std::move(options), stop, before);
    if (t && !p->draft.empty()) {
        const size_t got = count_letters(t->text), seen = count_letters(p->draft);
        if (got == 0 ? seen >= kSentence || has_speech(std::span(*pcm).subspan(before)) : p->misses(got, seen)) {
            log("speech: the text has {} letters, but the live words have {}", got, seen);
            t->text = p->draft;
        }
    }
    p->result = std::move(t);
}

// Continues when no piece is open.
struct Open {
    int                     count = 0;
    std::coroutine_handle<> waiter;

    void done() {
        if (--count == 0 && waiter) std::exchange(waiter, {}).resume();
    }
    auto operator co_await() {
        struct Awaiter {
            Open & open;
            bool   await_ready() { return open.count == 0; }
            void   await_suspend(std::coroutine_handle<> h) { open.waiter = h; }
            void   await_resume() {}
        };
        return Awaiter{ *this };
    }
};

}  // namespace

struct TakeTranscriber::State {
    Speech &                             speech;
    TakeOptions                          options;
    std::shared_ptr<void>                hold = speech.hold();
    std::vector<float>                   pcm;
    PauseCutter                          cutter{ PauseCutter::kDictation };
    Pieces                               pieces;  // In order, without gaps, from the start.
    std::shared_ptr<Piece>               early;   // The rest after the last piece, until a pause.
    std::unique_ptr<Speech::Stream>      stream;
    std::string                          draft;   // The live words after the last piece.
    size_t                               tail_end = 0;  // After the release of the key, the model works again and again until this position.
    Open                                 open;

    [[nodiscard]] size_t begin_of_rest() const { return pieces.empty() ? 0 : pieces.back()->end; }
    [[nodiscard]] std::span<const float> from(size_t begin) const { return std::span(pcm).subspan(begin); }
    [[nodiscard]] bool has_early() const { return early && early->begin == begin_of_rest(); }
    // The pieces and the early piece have all words until now: nothing is audible after them.
    [[nodiscard]] bool is_complete() const { return is_silent(from(has_early() ? early->end : begin_of_rest()), cutter.loudness().room()); }
    // Until `end`. It takes the live words. After a cut in a loud room, some of them are for the next piece.
    [[nodiscard]] std::shared_ptr<Piece> next_piece(size_t end) {
        using enum Piece::Source;
        return std::make_shared<Piece>(begin_of_rest(), end, std::exchange(draft, {}), pcm.size() - end >= ms_to_samples(1'000) ? other_sound : options.draft ? other_model : same);
    }
    // Probably between two words.
    [[nodiscard]] bool is_quiet_now() const { return loudness_of(std::span(pcm).last(std::min(pcm.size(), ms_to_samples(20)))) <= cutter.loudness().room() + kAudible; }

    void show() const {
        if (!options.live) return;
        auto texts = texts_of(pieces);
        texts.push_back(draft);
        options.live(join_pieces(texts));
    }
    // If every word until now has a result, this is the whole text.
    void tell() const {
        if (!options.early || open.count > 0 || !is_complete()) return;
        auto texts = texts_of(pieces);
        if (has_early()) texts.push_back(early->text());
        options.early(join_pieces(texts));
    }
};

namespace {
template <class State> Task<> run(std::shared_ptr<State> s, std::shared_ptr<Piece> p) {
    ++s->open.count;
    co_await transcribe(s->speech, p, [s](size_t begin, size_t end) { return copy(s->from(begin).first(end - begin)); }, s->options.speech, p->stop.get_token());
    s->open.done();
}
template <class State> void run_in_tail(const std::shared_ptr<State> & s);
// Transcribes the audio after the last piece before the end is sure.
template <class State> void run_early(const std::shared_ptr<State> & s) {
    if (s->is_complete()) return s->tell();
    if (s->early) s->early->stop.request_stop();
    s->early = std::make_shared<Piece>(s->begin_of_rest(), s->pcm.size());
    start([](std::shared_ptr<State> state) -> Task<> {
        co_await run(state, state->early);
        state->tell();
        run_in_tail(state);
    }(s));
}
// In the tail, the last word can end at each moment. So the model works again and again, until its text is complete.
template <class State> void run_in_tail(const std::shared_ptr<State> & s) {
    if (s->pcm.size() < s->tail_end && s->open.count == 0 && s->is_quiet_now() && !s->is_complete()) run_early(s);
}
// The live words after the last piece, with the audio since then.
template <class State> void start_stream(const std::shared_ptr<State> & s) {
    Speech & speech = s->options.draft ? *s->options.draft : s->speech;
    if (speech.state() == Speech::State::ready && !speech.info().streams) return;
    SpeechOptions options = s->options.speech;
    if (s->options.draft) options.language = s->options.draft_language;
    s->stream = speech.stream(std::move(options), [weak = std::weak_ptr(s)](const std::string & text) {
        const auto x = weak.lock();
        if (!x) return;
        x->draft = text;
        x->show();
    });
    s->stream->feed(s->from(s->begin_of_rest()));
}
}  // namespace

TakeTranscriber::TakeTranscriber(Speech & speech, TakeOptions options) : state_(std::make_shared<State>(speech, std::move(options))) {
    speech.warm_up();
    if (state_->options.live || state_->options.stream_is_final) start_stream(state_);
}
TakeTranscriber::~TakeTranscriber() {
    state_->options.live  = {};
    state_->options.early = {};
    state_->tail_end      = 0;
    state_->stream.reset();
    for (const auto & p : state_->pieces) p->stop.request_stop();
    if (state_->early) state_->early->stop.request_stop();
}
const std::vector<float> & TakeTranscriber::audio() const { return state_->pcm; }
const Loudness &           TakeTranscriber::loudness() const { return state_->cutter.loudness(); }
std::string                TakeTranscriber::text() const {
    auto texts = texts_of(state_->pieces);
    texts.push_back(state_->draft);
    return join_pieces(texts);
}

void TakeTranscriber::feed(std::span<const float> pcm) {
    State & s = *state_;
    s.pcm.append_range(pcm);
    if (s.stream) s.stream->feed(pcm);
    if (s.options.stream_is_final) return;
    const size_t silence = s.cutter.silence(), window = piece_window(s.speech.info());
    auto         cuts    = s.cutter.add(pcm);
    // In a loud room, the cutter hears no pause.
    if (const size_t begin = cuts.empty() ? s.begin_of_rest() : cuts.back(); s.pcm.size() - begin > window) {
        cuts.push_back(begin + split_audio(s.from(begin), window)[0].size());
        s.cutter.cut(cuts.back());
    }
    for (const size_t cut : cuts) {
        const auto piece = s.pieces.emplace_back(s.next_piece(cut));
        start([](std::shared_ptr<State> state, std::shared_ptr<Piece> p) -> Task<> {
            co_await run(state, p);
            state->show();
            state->tell();
        }(state_, piece));
        if (s.stream) start_stream(state_);
    }
    // A pause is often the end. The words until now are then ready when the user releases the key.
    constexpr size_t kPause = ms_to_samples(300);
    if (silence < kPause && s.cutter.silence() >= kPause) run_early(state_);
    else run_in_tail(state_);
}
void TakeTranscriber::set_vocabulary(std::vector<SpeechTerm> vocabulary) {
    state_->options.speech.vocabulary = std::move(vocabulary);
    if (state_->early) std::exchange(state_->early, {})->stop.request_stop();
}
void TakeTranscriber::prepare() {
    if (state_->options.stream_is_final) return;
    state_->tail_end = state_->pcm.size() + ms_to_samples(500);
    run_early(state_);
}

Task<Result<Transcript>> TakeTranscriber::finish() {
    const auto s     = state_;
    s->options.early = {};
    s->tail_end      = 0;
    if (s->options.stream_is_final && s->stream) {
        auto t = co_await s->stream->finish();
        if (t ? !t->text.empty() : t.error() == kCancelled) co_return t;
    }
    s->stream.reset();  // The result does not wait for the live words.
    const auto audio_ms = static_cast<double>(s->pcm.size()) / 16;
    const bool no_voice = s->pieces.empty() && !count_letters(s->draft) && !has_speech(s->pcm);

    const size_t begin = s->begin_of_rest(), window = piece_window(s->speech.info());
    const auto   early = s->has_early() ? s->early : nullptr;
    // After the last cut, there can be only silence.
    bool done = s->is_complete() && (early || (!s->pieces.empty() && !has_speech(s->from(begin))));
    if (done) {
        if (early) s->pieces.push_back(early);
        co_await s->open;
        // If the user sees more words than the early text has, the early text is not complete.
        done = (early && !*early->result) || !misses_words(early ? count_letters(early->text()) : 0, count_letters(s->draft));
        if (!done && early) s->pieces.pop_back();
    } else if (s->early) {
        s->early->stop.request_stop();
    }
    if (!done) {
        for (const auto part : split_audio(s->from(begin), window)) start(run(s, s->pieces.emplace_back(s->next_piece(s->begin_of_rest() + part.size()))));
        co_await s->open;
    }
    if (const auto texts = texts_of(s->pieces); s->pcm.size() <= window && asks_before_the_end(texts)) {
        s->early = std::make_shared<Piece>(0, s->pcm.size());
        co_await run(s, s->early);
        // If the model fails or misses words now, the text of the pieces is good enough.
        if (const auto & all = *s->early->result; all && !misses_words(count_letters(all->text), count_letters(join_pieces(texts)))) s->pieces = { s->early };
    }
    s->hold.reset();
    auto t = join(s->pieces);
    if (t) t->audio_ms = audio_ms;
    // A voice in loud noise is not clear, but the model can hear it.
    if (t && no_voice && count_letters(t->text) < kSentence) t->text.clear(), t->words.clear();
    co_return t;
}

Task<Result<Transcript>> transcribe_long(Speech & speech, Pcm pcm, SpeechOptions options, std::stop_token stop, Fn<void(double)> progress) {
    const auto sound = [pcm](size_t begin, size_t end) { return copy(std::span(*pcm).subspan(begin, end - begin)); };
    Pieces     pieces;
    for (const auto part : split_audio(*pcm, piece_window(speech.info()))) {
        const auto at = static_cast<size_t>(part.data() - pcm->data());
        const auto p  = pieces.emplace_back(std::make_shared<Piece>(at, at + part.size()));
        co_await transcribe(speech, p, sound, options, stop);
        if (!*p->result) co_return *p->result;
        if (progress) progress(static_cast<double>(p->end) / static_cast<double>(pcm->size()));
    }
    auto t = join(pieces);
    if (t) t->audio_ms = static_cast<double>(pcm->size()) / 16;
    co_return t;
}

}  // namespace cex
