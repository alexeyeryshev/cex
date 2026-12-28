#include "chunks.hpp"

#include "../audio/file.hpp"
#include "../audio/pauses.hpp"
#include "../base/text.hpp"

#include <algorithm>
#include <ranges>

namespace cex {
namespace {

// `trim` knows only the spaces of ASCII.
constexpr std::u32string_view kSpaces =
    U" \t\n\v\f\r\u0085\u00a0\u1680\u2000\u2001\u2002\u2003\u2004\u2005\u2006\u2007\u2008\u2009\u200a\u2028\u2029\u202f\u205f\u3000";

// Removes the characters of `set` at the end, or at both ends.
std::string_view trim_end(std::string_view s, std::u32string_view set) {
    size_t end = 0;
    for (size_t i = 0; i < s.size();)
        if (!set.contains(next_char(s, i))) end = i;
    return s.substr(0, end);
}
std::string_view trim_both(std::string_view s, std::u32string_view set) {
    s = trim_end(s, set);
    for (size_t i = 0, start = 0; i < s.size(); start = i)
        if (!set.contains(next_char(s, i))) return s.substr(start);
    return {};
}
bool has_word(std::string_view s) {
    for (size_t i = 0; i < s.size();)
        if (const char32_t c = next_char(s, i); is_letter(c) || (c < 0x80 && is_digit(static_cast<char>(c)))) return true;
    return false;
}

// A question mark at the end of a piece can be wrong, because the model did not hear the rest of the sentence.
bool asks_before_the_end(std::span<const std::string> texts) {
    return texts.size() > 1 && std::ranges::any_of(texts.first(texts.size() - 1), ends_with_question);
}

struct Piece {
    size_t                            begin = 0, end = 0;
    std::string                       draft;  // The live words, until the result is here.
    std::stop_source                  stop;
    std::optional<Result<Transcript>> result;

    [[nodiscard]] const std::string & text() const { return result && *result ? (*result)->text : draft; }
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
        Transcript & x = **p->result;
        t.run_ms += x.run_ms;
        t.encode_ms += x.encode_ms;
        t.decode_ms += x.decode_ms;
        for (auto & w : x.words) t.words.push_back({ w.start_ms + samples_to_ms(p->begin), w.end_ms + samples_to_ms(p->begin), std::move(w.text) });
    }
    t.text = join_pieces(texts_of(pieces));
    return t;
}

// An error of the engine can be a single event, for example after the Mac slept. So each piece has a second chance.
Task<Result<Transcript>> transcribe_piece(Speech & speech, Pcm pcm, SpeechOptions options, std::stop_token stop) {
    auto t = co_await speech.transcribe(pcm, options, stop);
    if (!t && t.error() != kCancelled) t = co_await speech.transcribe(pcm, options, stop);
    co_return t;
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
    Open                                 open;

    [[nodiscard]] size_t begin_of_rest() const { return pieces.empty() ? 0 : pieces.back()->end; }
    [[nodiscard]] std::span<const float> from(size_t begin) const { return std::span(pcm).subspan(begin); }
    // The pieces and the early piece have all words until now.
    [[nodiscard]] bool early_is_good() const { return early && early->begin == begin_of_rest() && !has_speech(from(early->end)); }

    void show() const {
        if (!options.live) return;
        auto texts = texts_of(pieces);
        texts.push_back(draft);
        options.live(join_pieces(texts));
    }
    // If every word until now has a result, this is the whole text.
    void tell() const {
        if (!options.early || open.count > 0) return;
        auto texts = texts_of(pieces);
        if (early_is_good()) texts.push_back(early->text());
        else if (has_speech(from(begin_of_rest()))) return;
        options.early(join_pieces(texts));
    }
};

namespace {
// Transcribes one piece. A silence phrase without speech is not a text.
template <class State> Task<> run(std::shared_ptr<State> s, std::shared_ptr<Piece> p) {
    ++s->open.count;
    const auto pcm = std::make_shared<std::vector<float>>(s->pcm.begin() + static_cast<ptrdiff_t>(p->begin), s->pcm.begin() + static_cast<ptrdiff_t>(p->end));
    auto       t   = co_await transcribe_piece(s->speech, pcm, s->options.speech, p->stop.get_token());
    if (t && is_silence_phrase(t->text) && !has_speech(*pcm)) t->text.clear();
    p->result = std::move(t);
    s->open.done();
}
// The live words after the last piece, with the audio since then.
template <class State> void start_stream(const std::shared_ptr<State> & s) {
    Speech & speech = s->options.draft ? *s->options.draft : s->speech;
    if (speech.state() == Speech::State::ready && !speech.info().streams) return;
    s->stream = speech.stream(s->options.speech, [weak = std::weak_ptr(s)](const std::string & text) {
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
    state_->stream.reset();
    for (const auto & p : state_->pieces) p->stop.request_stop();
    if (state_->early) state_->early->stop.request_stop();
}
const std::vector<float> & TakeTranscriber::audio() const { return state_->pcm; }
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
        const auto piece = std::make_shared<Piece>(s.begin_of_rest(), cut, std::exchange(s.draft, {}));
        s.pieces.push_back(piece);
        start([](std::shared_ptr<State> state, std::shared_ptr<Piece> p) -> Task<> {
            co_await run(state, p);
            state->show();
            state->tell();
        }(state_, piece));
        if (s.stream) start_stream(state_);
    }
    // A pause is often the end. The words until now are then ready when the user releases the key.
    constexpr size_t kPause = ms_to_samples(300);
    if (silence < kPause && s.cutter.silence() >= kPause) prepare();
}
void TakeTranscriber::set_vocabulary(std::vector<SpeechTerm> vocabulary) {
    state_->options.speech.vocabulary = std::move(vocabulary);
    if (state_->early) std::exchange(state_->early, {})->stop.request_stop();
}
void TakeTranscriber::prepare() {
    State & s = *state_;
    if (s.options.stream_is_final) return;
    if (s.early_is_good()) return s.tell();
    if (s.early) std::exchange(s.early, {})->stop.request_stop();
    const size_t begin = s.begin_of_rest();
    if (!has_speech(s.from(begin))) return s.tell();
    s.early = std::make_shared<Piece>(begin, s.pcm.size());
    start([](std::shared_ptr<State> state) -> Task<> {
        co_await run(state, state->early);
        state->tell();
    }(state_));
}

Task<Result<Transcript>> TakeTranscriber::finish() {
    const auto s = state_;
    s->options.early = {};
    if (s->options.stream_is_final && s->stream) {
        auto t = co_await s->stream->finish();
        if (t ? !t->text.empty() : t.error() == kCancelled) co_return t;
    }
    s->stream.reset();  // The result does not wait for the live words.
    const auto audio_ms = static_cast<double>(s->pcm.size()) / 16;
    if (s->pieces.empty() && !has_word(s->draft) && !has_speech(s->pcm)) co_return Transcript{ .audio_ms = audio_ms };

    const size_t begin = s->begin_of_rest(), window = piece_window(s->speech.info());
    if (s->early_is_good()) {
        s->early->draft = std::exchange(s->draft, {});
        s->pieces.push_back(s->early);
    } else {
        if (s->early) s->early->stop.request_stop();
        for (const auto part : split_audio(s->from(begin), window)) {
            const auto at = static_cast<size_t>(part.data() - s->pcm.data());
            s->pieces.push_back(std::make_shared<Piece>(at, at + part.size(), std::exchange(s->draft, {})));
            start(run(s, s->pieces.back()));
        }
    }
    co_await s->open;
    if (s->pcm.size() <= window && asks_before_the_end(texts_of(s->pieces))) {
        s->early = std::make_shared<Piece>(0, s->pcm.size());
        co_await run(s, s->early);
        if (*s->early->result) s->pieces = { s->early };  // After an error, the text of the pieces is good enough.
    }
    s->hold.reset();
    auto t = join(s->pieces);
    if (t) t->audio_ms = audio_ms;
    co_return t;
}

Task<Result<Transcript>> transcribe_long(Speech & speech, Pcm pcm, SpeechOptions options, std::stop_token stop, Fn<void(double)> progress) {
    Pieces pieces;
    for (const auto part : split_audio(*pcm, piece_window(speech.info()))) {
        const auto at = static_cast<size_t>(part.data() - pcm->data());
        const auto p  = pieces.emplace_back(std::make_shared<Piece>(at, at + part.size()));
        p->result     = co_await transcribe_piece(speech, std::make_shared<std::vector<float>>(part.begin(), part.end()), options, stop);
        if (!*p->result) co_return *p->result;
        if (is_silence_phrase(p->text()) && !has_speech(part)) (*p->result)->text.clear();
        if (progress) progress(static_cast<double>(p->end) / static_cast<double>(pcm->size()));
    }
    auto t = join(pieces);
    if (t) t->audio_ms = static_cast<double>(pcm->size()) / 16;
    co_return t;
}

size_t piece_window(const SpeechInfo & info) {
    const auto is      = [&](std::string_view name) { return find_ascii(info.architecture, name) != std::string::npos; };
    int64_t    seconds = 30;
    if (is("whisper") || is("sensevoice") || is("funasr")) seconds = 28;
    else if (is("cohere")) seconds = 32;
    else if (is("parakeet") || is("nemotron") || is("nemo") || is("qwen")) seconds = 45;
    // Stay one second below the limit of the model.
    const int64_t ms = info.max_audio_ms >= 5'000 ? std::min(seconds * 1000, info.max_audio_ms - 1'000) : seconds * 1000;
    return ms_to_samples(ms);
}
std::string join_pieces(std::span<const std::string> texts) {
    std::string out;
    for (const std::string & t : texts) {
        const auto text = trim_both(t, kSpaces);
        if (text.empty()) continue;
        if (!out.empty() && !std::string_view(",.!?;:").contains(text.front())) out += ' ';
        out += text;
    }
    return out;
}
bool ends_with_question(std::string_view text) {
    const auto end = trim_end(trim_end(text, kSpaces), U"'\"”’)]}）】」』》—");
    return end.ends_with('?') || end.ends_with("？");
}
bool is_silence_phrase(std::string_view text) {
    constexpr std::string_view kPhrases[] = { "thank you", "thank you very much", "thank you so much", "thank you for watching", "thanks for watching", "thanks", "okay", "ok", "bye", "bye bye", "you" };
    const auto words = trim_both(text, U" \t\r\n.,!?;:-–—…。，！？；：、'’‘“”\"()[]{}");
    return std::ranges::any_of(kPhrases, [&](auto p) { return equal_ascii(p, words); });
}

}  // namespace cex
