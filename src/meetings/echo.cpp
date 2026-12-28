#include "echo.hpp"

#include "../audio/file.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <ranges>
#include <set>

namespace cex {
namespace {

constexpr int     kFrame   = kSampleRate / 50;
constexpr int64_t kFrameMs = 20;
constexpr float   kSilence = -100, kLoud = -55;  // In dB. The voice of the others is louder than `kLoud`.

int16_t packed(double mean_square) { return static_cast<int16_t>(std::clamp(10 * std::log10(mean_square + 1e-10), -100.0, 100.0) * 256); }

float percentile(std::vector<float> values, float fraction) {
    const auto at = values.begin() + static_cast<ptrdiff_t>(static_cast<float>(values.size() - 1) * fraction + 0.5f);
    std::ranges::nth_element(values, at);
    return *at;
}

// The loudness of a track. A frame outside of the track is silent.
struct Loudness {
    std::span<const int16_t> levels;
    int64_t size() const { return std::ssize(levels); }
    float   operator[](int64_t frame) const { return frame >= 0 && frame < size() ? static_cast<float>(levels[static_cast<size_t>(frame)]) / 256 : kSilence; }
};

// Something that a person said.
struct Speech {
    int64_t                  start_ms = 0, end_ms = 0;
    std::vector<std::string> words;
};

// Finds out who said something that the microphone heard.
class EchoJudge {
  public:
    EchoJudge(const MeetingLevels & levels, std::vector<Speech> others) : mic_{ levels.of(MeetingTrack::microphone) }, system_{ levels.of(MeetingTrack::system) }, others_(std::move(others)) {}

    bool is_echo(const Speech & s, bool words_count) const {
        const auto who = loudness_tells(s);
        return who == Who::others || (words_count && (who == Who::user ? repeats(s) : same_words(s) >= 0.60f));
    }
    // The user said it, although the words around it are an echo.
    bool is_user(const Speech & s) const { return loudness_tells(s) == Who::user && !repeats(s); }

  private:
    enum class Who : uint8_t { unknown, user, others };

    Who                    loudness_tells(const Speech & s) const;
    std::optional<int64_t> delay_at(int64_t frame) const;
    std::optional<int64_t> find_delay(int64_t from, int64_t to) const;
    float                  room_sound(int64_t frame, int64_t delay) const;
    std::optional<float>   loss(int64_t from, int64_t to, int64_t delay, size_t min_frames) const;
    float                  same_words(const Speech & s) const;
    bool                   repeats(const Speech & s) const;

    Loudness                                            mic_, system_;
    std::vector<Speech>                                 others_;
    mutable std::map<int64_t, std::optional<int64_t>>   delays_;  // For each 10 seconds.
};

// The delay with the best correlation, if the microphone follows the system track at all.
std::optional<int64_t> EchoJudge::find_delay(int64_t from, int64_t to) const {
    constexpr int kThreshold = static_cast<int>(kLoud) * 256;
    double        best       = 0.20;
    std::optional<int64_t> found;
    for (int64_t delay = -15; delay <= 60; ++delay) {
        // The sums are integers, so the compiler can add many frames at once.
        const int64_t first = std::max(from, delay), last = std::min(to, system_.size() + delay);
        int64_t       n = 0, x = 0, y = 0, xx = 0, yy = 0, xy = 0;
        for (int64_t f = first; f < last; ++f) {
            const int s = system_.levels[static_cast<size_t>(f - delay)], loud = s > kThreshold, b = loud * s, a = loud * mic_.levels[static_cast<size_t>(f)];
            n += loud, x += a, y += b, xx += a * a, yy += b * b, xy += a * b;
        }
        const double spread = static_cast<double>(n * xx - x * x) * static_cast<double>(n * yy - y * y);
        if (n < 25 || spread <= 0) continue;
        if (const double correlation = static_cast<double>(n * xy - x * y) / std::sqrt(spread); correlation > best || (!found && correlation >= best)) best = correlation, found = delay;
    }
    return found;
}

std::optional<int64_t> EchoJudge::delay_at(int64_t frame) const {
    constexpr int64_t kBlock = 500, kReach = 3000;
    const int64_t     block  = frame / kBlock, center = block * kBlock + kBlock / 2;
    const auto [at, added] = delays_.try_emplace(block);
    if (added) at->second = find_delay(std::max<int64_t>(0, center - kReach), std::min(center + kReach, mic_.size()));
    return at->second;
}

// The system track as the room gives it to the microphone: the sound becomes weak in some frames.
float EchoJudge::room_sound(int64_t frame, int64_t delay) const {
    constexpr float kDecay = 1.5f;
    const int64_t   source = frame - delay;
    float           out    = std::max(system_[source + 1] - kDecay, kSilence);
    for (int r = 0; r <= 8; ++r) out = std::max(out, system_[source - r] - static_cast<float>(r) * kDecay);
    return out;
}

// The level of the echo compared with the system track.
std::optional<float> EchoJudge::loss(int64_t from, int64_t to, int64_t delay, size_t min_frames) const {
    std::vector<float> loud, difference;
    for (int64_t f = from; f < to; ++f)
        if (const float level = system_[f - delay]; level > kLoud) loud.push_back(level);
    if (loud.size() < min_frames) return {};
    const float typical = percentile(std::move(loud), 0.50f);
    for (int64_t f = from; f < to; ++f)
        if (system_[f - delay] >= typical) difference.push_back(mic_[f] - room_sound(f, delay));
    return percentile(std::move(difference), 0.35f);
}

EchoJudge::Who EchoJudge::loudness_tells(const Speech & s) const {
    constexpr int64_t kContextMs = 5000;
    const int64_t     first = s.start_ms / kFrameMs, last = std::max(first + 1, s.end_ms / kFrameMs);
    const int64_t     from = std::max<int64_t>(0, s.start_ms - kContextMs) / kFrameMs, to = std::min(mic_.size(), (s.end_ms + kContextMs) / kFrameMs);
    if (from >= to) return Who::unknown;
    const auto  frames = [](int64_t a, int64_t b) { return std::views::iota(a, std::max(a, b)); };
    const float noise  = std::min(-50.f, percentile(frames(from, to) | std::views::transform([&](int64_t f) { return mic_[f]; }) | std::ranges::to<std::vector>(), 0.10f));
    const auto  active = frames(first, last) | std::views::filter([&](int64_t f) { return mic_[f] >= noise + 6; }) | std::ranges::to<std::vector>();

    const auto delay = delay_at((first + last) / 2);
    if (!delay) return active.size() >= 10 ? Who::user : Who::unknown;
    const auto before = loss(from, first, *delay, 10), after = loss(last, to, *delay, 10);
    const auto echo   = before && after ? std::min(before, after) : before ? before : after ? after : loss(from, to, *delay, 1);
    if (!echo) return Who::unknown;

    // Sound that is much louder than the echo comes from the user.
    const auto own = active | std::views::filter([&](int64_t f) { return mic_[f] > std::max(*echo + room_sound(f, *delay), noise) + 9; }) | std::ranges::to<std::vector>();
    if (active.size() < 10) {
        const auto remote = std::ranges::count_if(frames(first, last), [&](int64_t f) { return room_sound(f, *delay) > kLoud; });
        return own.empty() && remote * 2 >= last - first ? Who::others : Who::unknown;
    }
    const float share = static_cast<float>(own.size()) / static_cast<float>(active.size());
    if (share >= 0.50f) return Who::user;
    // Half a second of sound in one second is a word of the user.
    const bool word = std::ranges::any_of(std::views::iota(size_t{ 24 }, std::max<size_t>(own.size(), 24)), [&](size_t i) { return own[i] - own[i - 24] < 50; });
    return share <= 0.20f && !word ? Who::others : Who::unknown;
}

constexpr int64_t kWindowMs = 1500;

// The part of the words that the others said at about the same time.
float EchoJudge::same_words(const Speech & s) const {
    std::set<std::string_view> heard;
    for (const Speech & o : others_)
        if (o.start_ms < s.end_ms + kWindowMs && std::max<int64_t>(0, s.start_ms - kWindowMs) < o.end_ms) heard.insert(o.words.begin(), o.words.end());
    const auto same = std::ranges::count_if(s.words, [&](const auto & word) { return heard.contains(word); });
    return s.words.empty() ? 0 : static_cast<float>(same) / static_cast<float>(s.words.size());
}

// The same sentence a moment later: loud speakers in a loud room.
bool EchoJudge::repeats(const Speech & s) const {
    return s.words.size() >= 6 && std::ranges::any_of(others_, [&](const Speech & o) {
        const int64_t delay = s.start_ms - o.start_ms;
        return delay >= 300 && delay <= kWindowMs && std::abs(s.end_ms - o.end_ms) <= kWindowMs && !std::ranges::search(o.words, s.words).empty();
    });
}

}  // namespace

void MeetingLevels::add(MeetingTrack track, std::span<const float> pcm) {
    auto & [levels, squares, samples] = tracks_[std::to_underlying(track)];
    for (const float v : pcm) {
        squares += static_cast<double>(v) * v;
        if (++samples == kFrame) levels.push_back(packed(squares / kFrame)), squares = 0, samples = 0;
    }
}

void MeetingLevels::skip(MeetingTrack track, int64_t samples) {
    auto &        t   = tracks_[std::to_underlying(track)];
    const int64_t all = t.samples + samples;
    if (all < kFrame) return void(t.samples = static_cast<int>(all));
    t.levels.push_back(packed(t.squares / kFrame));
    t.levels.resize(t.levels.size() + static_cast<size_t>(all / kFrame - 1), packed(0));
    t.squares = 0;
    t.samples = static_cast<int>(all % kFrame);
}

int64_t remove_echoes(std::vector<MeetingLine> & lines, const MeetingLevels & levels) {
    std::vector<Speech> others, mine;
    for (const auto & l : lines) (l.track == MeetingTrack::system ? others : mine).push_back({ l.start_ms, l.end_ms, spoken_words(l.text) });
    const EchoJudge   judge(levels, std::move(others));
    std::vector<bool> echo;
    int64_t           count = 0;
    // The lines of one utterance follow each other in less than 700 ms.
    for (const auto utterance : mine | std::views::chunk_by([](const Speech & a, const Speech & b) { return b.start_ms - a.end_ms <= 700; })) {
        Speech all{ .start_ms = utterance.front().start_ms };
        for (const Speech & s : utterance) all.end_ms = std::max(all.end_ms, s.end_ms), all.words.append_range(s.words);
        const bool whole   = judge.is_echo(all, true), alone = std::ranges::distance(utterance) == 1;
        int64_t    removed = 0;
        for (const Speech & s : utterance) {
            echo.push_back(whole ? !judge.is_user(s) : !alone && judge.is_echo(s, s.words.size() >= 3));
            removed += echo.back();
        }
        count += whole ? removed > 0 : removed;
    }
    size_t at = 0;
    std::erase_if(lines, [&](const MeetingLine & l) { return l.track == MeetingTrack::microphone && echo[at++]; });
    return count;
}

}  // namespace cex
