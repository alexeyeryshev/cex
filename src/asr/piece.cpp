#include "piece.hpp"

#include "../audio/file.hpp"
#include "../audio/pauses.hpp"
#include "../base/text.hpp"
#include "invented.hpp"

#include <algorithm>
#include <array>
#include <ranges>

namespace cex {
namespace {

// `trim` knows only the spaces of ASCII.
constexpr std::u32string_view kSpaces =
    U" \t\n\v\f\r\u0085\u00a0\u1680\u2000\u2001\u2002\u2003\u2004\u2005\u2006\u2007\u2008\u2009\u200a\u2028\u2029\u202f\u205f\u3000";

std::string_view trim_both(std::string_view s, std::u32string_view set) {
    s = trim_end(s, set);
    for (size_t i = 0, start = 0; i < s.size(); start = i)
        if (!set.contains(next_char(s, i))) return s.substr(start);
    return {};
}

// Removes the words before `ms`, and makes `ms` the start.
void keep_words_after(Transcript & t, int64_t ms) {
    constexpr int64_t kLate = 160;  // A model can give the start of a word this much too late.
    const auto        kept  = std::ranges::find_if(t.words, [&](const SpokenWord & w) { return w.start_ms > ms + kLate; });
    size_t            begin = 0;
    for (const SpokenWord & w : std::ranges::subrange(t.words.begin(), kept))
        if (const size_t at = t.text.find(w.text, begin); at != std::string::npos) begin = at + w.text.size();
    t.text = kept == t.words.end() ? "" : trim_both(std::string_view(t.text).substr(begin), kSpaces);
    t.words.erase(t.words.begin(), kept);
    for (SpokenWord & w : t.words) w.start_ms -= ms, w.end_ms -= ms;
}

// Three steps of a 16-bit file. Without a louder sample there are no words, and the model does not see the piece. Do not use
// `has_speech` for this: it misses a quiet voice in noise, and the model does not.
bool is_mute(std::span<const float> pcm) {
    return std::ranges::none_of(pcm, [](float v) { return std::abs(v) >= 1e-4f; });
}

}  // namespace

Result<Transcript> transcribe_piece(std::span<const float> pcm, size_t before, const SpeechOptions & options,
                                    Fn<Result<Transcript>(std::span<const float>, const SpeechOptions &)> run) {
    const auto piece = pcm.subspan(before);
    if (is_mute(piece)) return Transcript{};
    SpeechOptions with_times = options;
    with_times.word_times    = true;
    const auto with_before   = [&](Transcript t) {
        keep_words_after(t, samples_to_ms(before));
        if (!options.word_times) t.words.clear();
        return t;
    };
    // The rest after a cut can be very soft words, or only noise. A model can invent a "Yeah." for noise alone, but not if it also
    // hears the words before it.
    if (before > 0 && !has_speech(piece)) {
        auto t = run(pcm, with_times);
        if (!t || t->text.empty() || !t->words.empty()) return std::move(t).transform(with_before);
    }
    auto t = run(piece, options);
    if (!t || !(t->text.empty() || is_silence_phrase(t->text))) return t;
    if (!has_speech(piece)) {
        t->text.clear(), t->words.clear();
        return t;
    }
    // The same sound with other limits gives the words: together with the sound before it, or in two halves.
    if (t->text.empty() && before > 0) {
        auto again = run(pcm, with_times).transform(with_before);
        if (!again) return again;
        append(*t, std::move(*again), 0);
    }
    if (t->text.empty() && piece.size() > ms_to_samples(2'000)) {
        for (const auto half : split_audio(piece, piece.size() * 2 / 3)) {
            if (!has_speech(half)) continue;
            auto again = run(half, options);
            if (!again) return again;
            append(*t, std::move(*again), samples_to_ms(static_cast<size_t>(half.data() - piece.data())));
        }
    }
    return t;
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

std::vector<float> with_silence(std::span<const float> pcm) {
    constexpr size_t   kShortest = 24'000, kEnd = 6'400;
    const size_t       size = std::max(pcm.size(), kShortest) + kEnd;
    std::vector<float> out;
    out.reserve(size);
    out.append_range(pcm);
    out.resize(size);
    return out;
}

void append(Transcript & to, Transcript piece, int64_t ms) {
    if (to.text.empty()) to.language = piece.language;
    else if (!piece.text.empty() && piece.language != to.language) to.language.clear();
    to.text = join_pieces(std::array{ std::move(to.text), std::move(piece.text) });
    to.run_ms += piece.run_ms;
    to.encode_ms += piece.encode_ms;
    to.decode_ms += piece.decode_ms;
    for (SpokenWord & w : piece.words) to.words.push_back({ w.start_ms + ms, w.end_ms + ms, std::move(w.text) });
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

}  // namespace cex
