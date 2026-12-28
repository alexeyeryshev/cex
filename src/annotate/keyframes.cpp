#include "keyframes.hpp"

#include "sketch.hpp"

namespace cex::annotate {
namespace {

constexpr int64_t kSameMoment = 350;   // Marks that end at nearly the same time share a picture.
constexpr int64_t kPause      = 1500;  // A new clause begins after this silence.

template <class T> std::vector<T> by_time(std::span<const T> list, int64_t T::*time) {
    std::vector<T> out(list.begin(), list.end());
    std::ranges::stable_sort(out, {}, time);
    return out;
}

std::vector<Keyframe> choose(const Annotation & a) {
    const size_t          budget = keyframe_budget(a.duration_ms);
    std::vector<Keyframe> out;
    // Each mark gets a picture, also above the budget: a mark that nobody can see has no meaning.
    int64_t first = 0;
    for (const Mark & m : by_time<Mark>(a.marks, &Mark::t1)) {
        if (!out.empty() && m.t1 - first <= kSameMoment) out.back().t = m.t1;
        else out.push_back({ .t = first = m.t1, .reason = "mark", .event = m.description, .mark_id = m.id });
    }
    // Then clicks and sentences, if no picture is near.
    const auto add = [&](int64_t t, int64_t distance, std::string_view reason, const std::string & event) {
        if (out.size() < budget && std::ranges::none_of(out, [&](const Keyframe & k) { return std::abs(k.t - t) < distance; }))
            out.push_back({ .t = t, .reason = std::string(reason), .event = event });
    };
    for (const Event & e : by_time<Event>(a.events, &Event::t))
        if (e.kind.contains("click")) add(e.t, 900, "click", e.detail.empty() ? e.kind : e.detail);
    if (a.transcript)
        for (const Words & s : by_time<Words>(a.transcript->segments, &Words::t0)) add(s.t0, 1800, "transcript", s.text);
    if (out.empty()) out.push_back({ .t = a.duration_ms / 2, .reason = "overview" });
    std::ranges::stable_sort(out, {}, &Keyframe::t);
    for (Keyframe & k : out) k.index = static_cast<uint64_t>(&k - out.data()) + 1, k.file = std::format("frames/frame-{:02}.png", k.index);
    return out;
}

// Finds the picture that shows a mark.
const Keyframe * picture_of(const Mark & m, std::span<const Keyframe> frames) {
    const auto nearest = [&](const auto & fits) {
        const Keyframe * best = nullptr;
        for (const Keyframe & k : frames)
            if (const int64_t d = std::abs(k.t - m.t1); d <= kSameMoment && fits(k) && (!best || d < std::abs(best->t - m.t1))) best = &k;
        return best;
    };
    if (const auto own = std::ranges::find(frames, m.id, &Keyframe::mark_id); own != frames.end() && !m.id.empty()) return &*own;
    // The picture of a group is at the end of its last mark, so a later picture is the better one.
    if (const auto * k = nearest([&](const Keyframe & f) { return f.reason == "mark" && f.t >= m.t1; })) return k;
    if (const auto * k = nearest([](const Keyframe & f) { return f.reason == "mark"; })) return k;
    return nearest([](const Keyframe &) { return true; });
}

// --- Words ------------------------------------------------------------------------------------------------------

constexpr std::u32string_view kSentenceEnds = U".!?;:。！？；：", kClosers = U"\"')]”’", kCommas = U",，";

std::u32string code_points(std::string_view s) {
    std::u32string out;
    for (size_t i = 0; i < s.size();) out += next_char(s, i);
    return out;
}

// A letter or a digit of any language.
bool is_word_char(char32_t c) {
    if (c < 0xc0) return c < 0x80 && is_alnum(static_cast<char>(c));
    constexpr std::pair<char32_t, char32_t> kPunctuation[] = { { 0x2000, 0x206f }, { 0x3000, 0x303f }, { 0xff00, 0xff0f }, { 0xff1a, 0xff20 }, { 0xff3b, 0xff40 }, { 0xff5b, 0xff65 } };
    return std::ranges::none_of(kPunctuation, [&](const auto & range) { return c >= range.first && c <= range.second; });
}
size_t count_words(std::string_view text) {
    const auto n = std::ranges::count_if(split_words(text), [](std::string_view w) { return std::ranges::any_of(code_points(w), is_word_char); });
    return std::max<size_t>(1, static_cast<size_t>(n));
}

char32_t last_char(std::string_view text) {
    const auto     chars = code_points(text);
    const size_t   at    = chars.find_last_not_of(std::u32string(kClosers) + U' ');
    return at == chars.npos ? 0 : chars[at];
}
bool ends_sentence(std::string_view text) { return kSentenceEnds.contains(last_char(text)); }

// Some models give "don" and "'t", or a comma, as separate words. They belong to the word before.
bool joins_word_before(std::string_view word) {
    std::u32string c = code_points(word);
    if (c.empty()) return false;
    if (std::ranges::none_of(c, is_word_char)) return (std::u32string(kSentenceEnds) + U",、，'’)]”").contains(c[0]);
    if (c[0] != '\'' && c[0] != U'’') return false;
    while (kSentenceEnds.contains(c.back()) || c.back() == ',') c.pop_back();
    static constexpr std::u32string_view kEndings[] = { U"s", U"d", U"m", U"t", U"ve", U"re", U"ll" };
    for (char32_t & x : c) x = x < 0x80 ? static_cast<char32_t>(lower_ascii(std::string(1, static_cast<char>(x)))[0]) : x;
    return std::ranges::contains(kEndings, std::u32string_view(c).substr(1));
}
void add_word(std::string & text, std::string_view word) {
    if (!text.empty() && !joins_word_before(word) && !text.ends_with('(') && !text.ends_with('[') && !text.ends_with("“")) text += ' ';
    text += word;
}

// Gives each word to the picture that was on the screen when the user said it. A picture starts with the clause that the
// user said at that time, so no sentence is in two parts. No word is lost, and no word is there twice.
void give_words(std::vector<Keyframe> & frames, std::span<const Mark> marks, const Transcript & t) {
    if (frames.empty()) return;
    std::vector<Words> units, clauses;
    for (const Words & w : by_time<Words>(t.words.empty() ? t.segments : t.words, &Words::t0))
        if (!trim(w.text).empty()) units.push_back({ w.t0, w.t1, std::string(trim(w.text)) });
    size_t length = 0;  // The words of the last clause.
    for (size_t i = 0; i < units.size(); ++i) {
        const Words & u      = units[i];
        const auto    is_new = [&] {
            const Words & before = units[i - 1];
            return ends_sentence(before.text) || (length >= 3 && kCommas.contains(last_char(before.text))) || u.t0 - before.t1 >= kPause ||
                   std::ranges::any_of(t.segments, [&](const Words & s) { return std::abs(s.t0 - u.t0) <= 20; });
        };
        if (i == 0 || is_new()) clauses.push_back(u), length = 0;
        else clauses.back().t1 = std::max(clauses.back().t1, u.t1);
        length += count_words(u.text);
    }

    std::vector<int64_t> starts;
    for (Keyframe & k : frames) {
        int64_t time = k.t;  // The user speaks while the pen is down, so the words of a mark start with its first stroke.
        for (const Mark & m : marks)
            if (k.shows(m)) time = std::min(time, m.t0);
        const auto clause = std::ranges::find_if(clauses, [&](const Words & c) { return c.t0 <= time && time <= c.t1; });
        int64_t    start  = clause == clauses.end() ? time : clause->t0;
        if (!starts.empty() && start <= starts.back()) start = std::max(time, starts.back() + 1);
        starts.push_back(start);
        k.said.clear();
    }
    for (const Words & u : units) {
        auto at = static_cast<size_t>(std::max<ptrdiff_t>(std::ranges::upper_bound(starts, u.t0 + 50) - starts.begin() - 1, 0));
        if (joins_word_before(u.text)) {
            size_t before = at;
            while (before > 0 && frames[before].said.empty()) --before;
            if (!frames[before].said.empty()) at = before;
        }
        add_word(frames[at].said, u.text);
    }
    if (units.empty()) frames[0].said = trim(t.text);
}

}  // namespace

size_t keyframe_budget(int64_t duration_ms) { return static_cast<size_t>(std::min<int64_t>(12, 6 + std::max<int64_t>(0, duration_ms - 20'000) / 20'000)); }

void describe(Annotation & a) {
    for (Stroke & s : a.strokes) simplify(s, 10);
    a.marks     = group_marks(a.strokes);
    a.keyframes = choose(a);
    for (Mark & m : a.marks)
        if (const Keyframe * k = picture_of(m, a.keyframes)) m.frame = k->file;
    if (a.transcript) give_words(a.keyframes, a.marks, *a.transcript);
    a.autocrop = crop_around(a.marks, a.events);
}

void drop_missing(Annotation & a, const Fn<bool(const Keyframe &)> & exists) {
    if (!std::erase_if(a.keyframes, [&](const Keyframe & k) { return !exists(k); })) return;
    for (Mark & m : a.marks)
        if (!std::ranges::contains(a.keyframes, m.frame, &Keyframe::file)) m.frame.clear();
    if (a.transcript) give_words(a.keyframes, a.marks, *a.transcript);
}

std::vector<Still> stills_of(const Annotation & a) {
    std::vector<Still> out;
    for (const Keyframe & k : a.keyframes) {
        Still              still{ .file = k.file, .t = k.t };
        std::vector<bool>  inked(a.strokes.size());
        std::vector<Mark>  marks;
        std::vector<Event> clicks;
        for (const Mark & m : by_time<Mark>(a.marks, &Mark::t0)) {
            if (m.frame != k.file) continue;
            marks.push_back(m);
            for (const uint64_t s : m.strokes)
                if (s < inked.size()) inked[s] = true;
            still.badges.push_back({ std::string(trim(m.label).empty() ? trim(m.id) : trim(m.label)), m.box });
        }
        // Ink stays on its own picture. The laser pointer is on the pictures that show it live.
        for (size_t i = 0; i < a.strokes.size(); ++i)
            if (const Stroke & s = a.strokes[i]; s.laser() ? s.t0 <= k.t && k.t <= s.t1 + kLaserTime : inked[i]) still.strokes.push_back(s);
        std::ranges::copy_if(a.events, std::back_inserter(clicks), [&](const Event & e) { return std::abs(e.t - k.t) <= 1500; });
        still.crop = crop_around(marks, clicks).value_or(still.crop);
        out.push_back(std::move(still));
    }
    return out;
}

Transcript spread_words(std::string_view text, int64_t t0, int64_t t1) {
    Transcript    out{ .text = std::string(trim(text)), .estimated = true };
    const auto    words = split_words(text);
    const int64_t span  = std::max<int64_t>(0, t1 - t0);
    int64_t       total = 0, done = 0;
    for (const auto w : words) total += static_cast<int64_t>(count_chars(w));
    const auto time = [&] { return t0 + (total ? span * done / total : 0); };
    for (const auto w : words) {
        Words word{ .t0 = time(), .text = std::string(w) };
        done += static_cast<int64_t>(count_chars(w));
        word.t1 = time();
        out.words.push_back(std::move(word));
    }
    out.segments = segments_of(out.words);
    return out;
}

std::vector<Words> segments_of(std::span<const Words> words) {
    std::vector<Words> out;
    bool               open = false;
    for (size_t i = 0; i < words.size(); ++i) {
        if (!open) out.push_back({ .t0 = words[i].t0 });
        out.back().t1 = std::max(out.back().t1, words[i].t1);
        if (!trim(words[i].text).empty()) add_word(out.back().text, trim(words[i].text));
        open = !ends_sentence(words[i].text) && !(i + 1 < words.size() && words[i + 1].t0 - words[i].t1 >= kPause);
    }
    std::erase_if(out, [](const Words & s) { return s.text.empty(); });
    return out;
}

}  // namespace cex::annotate
