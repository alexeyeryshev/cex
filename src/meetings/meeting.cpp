#include "meeting.hpp"

#include "format.hpp"

#include <algorithm>
#include <ranges>

namespace cex {
namespace {

struct Range {
    char32_t first, last;
};
// Characters that change the look of a line but have no picture: controls, soft hyphens, joiners, and direction marks.
constexpr Range kInvisible[] = { { 0, 0x1F },          { 0x7F, 0x9F },     { 0xAD, 0xAD },     { 0x34F, 0x34F },     { 0x61C, 0x61C },
                                 { 0x200B, 0x200F },   { 0x202A, 0x202E }, { 0x2060, 0x206F }, { 0xFE00, 0xFE0F },   { 0xFEFF, 0xFEFF } };
constexpr Range kSpaces[]    = { { 0x09, 0x0D },       { 0x20, 0x20 },     { 0xA0, 0xA0 },     { 0x2000, 0x200A },   { 0x2028, 0x2029 },
                                 { 0x202F, 0x202F },   { 0x205F, 0x205F }, { 0x3000, 0x3000 } };
constexpr Range kNameChars[] = { { '0', '9' }, { 'A', 'Z' }, { 'a', 'z' }, { 0xC0, 0xD6 }, { 0xD8, 0xF6 }, { 0xF8, 0x1FFF }, { 0x2070, 0x10FFFF } };

constexpr bool in(std::span<const Range> ranges, char32_t c) {
    return std::ranges::any_of(ranges, [c](const Range & r) { return c >= r.first && c <= r.last; });
}
constexpr bool valid(int64_t v) { return v >= 0 && v <= kMaxTime; }

}  // namespace

std::string_view Meeting::shown_title() const {
    const auto own = trim(title);
    if (title_source == TitleSource::user && !own.empty()) return own;
    if (const auto t = notes ? trim(notes->title) : ""; !t.empty()) return t;
    if (const auto t = trim(provisional_title); title_source != TitleSource::user && !t.empty()) return t;
    return own.empty() ? "Meeting" : own;
}

std::string Meeting::label(const MeetingLine & line) const {
    if (imported) return "Speaker";
    if (line.track == MeetingTrack::microphone) return "You";
    const auto * s = speaker(line.speaker);
    return s ? s->name : "Them";
}

int64_t Meeting::utc_offset() const { return created_tz_offset_secs.value_or(local_utc_offset(created_at_ms)); }

int64_t Meeting::length_ms(int64_t now) const {
    if (duration_ms) return *duration_ms;
    return in_progress ? std::max<int64_t>(0, now - created_at_ms) : 0;
}

const MeetingSpeaker * Meeting::speaker(std::string_view speaker_id) const {
    const auto at = std::ranges::find(speakers, speaker_id, &MeetingSpeaker::id);
    return at == speakers.end() ? nullptr : &*at;
}

std::string Meeting::add_speaker(std::string name, NameSource from) {
    std::string next = "s1";
    for (int n = 2; speaker(next); ++n) next = std::format("s{}", n);
    speakers.push_back({ next, std::move(name), from });
    return next;
}

bool Meeting::name_speaker(std::string_view speaker_id, std::string name, NameSource from) {
    const auto at = std::ranges::find(speakers, speaker_id, &MeetingSpeaker::id);
    if (at == speakers.end()) return speakers.push_back({ std::string(speaker_id), std::move(name), from }), true;
    if (from < at->from) return false;
    at->name = std::move(name);
    at->from = from;
    return true;
}

Result<Meeting> parse_manifest(std::string_view text) {
    const auto j = json::parse(text);
    if (!j) return fail("invalid manifest JSON");
    for (const auto key : { "id", "title", "status" })
        if (const auto * v = j->find(key); !v || !v->string()) return fail("manifest missing {}", key);
    if (!parse_name<MeetingStatus>(j->str("status"))) return fail("manifest invalid status");
    Meeting m;
    m.retention_applies = false;
    m.created_at_ms     = -1;
    from_json(*j, m);
    if (!valid(m.created_at_ms)) return fail("manifest missing created_at_ms");

    for (auto * time : { &m.ended_at_ms, &m.duration_ms, &m.audio_removed_at_ms })
        if (*time && !valid(**time)) time->reset();
    if (std::abs(m.created_tz_offset_secs.value_or(0)) > 86'400) m.created_tz_offset_secs.reset();
    for (const auto t : kMeetingTracks)
        if (auto & track = m.track(t); track.sample_rate <= 0 || !valid(track.samples)) track = { .file = track.file };
    // Hex 3 did not save the source of a title.
    if (!j->find("title_source") && m.title != standard_title(m.app, m.created_at_ms, m.created_tz_offset_secs.value_or(0))) m.title_source = TitleSource::user;

    std::erase_if(m.chapters, [](const MeetingChapter & c) { return !valid(c.start_ms); });
    for (auto & s : std::exchange(m.speakers, {}))
        if (auto name = clean_speaker_name(s.name); id_number(s.id, 's') && !name.empty() && !m.speaker(s.id)) m.speakers.push_back({ s.id, std::move(name), s.from });
    return m;
}

std::vector<MeetingLine> parse_lines(std::string_view ndjson) {
    std::vector<MeetingLine> out;
    for (const auto row : split(ndjson, '\n')) {
        const auto j = trim(row).empty() ? std::nullopt : json::parse(row);
        if (!j || !j->find("text") || !j->find("text")->string() || !parse_name<MeetingTrack>(j->str("source"))) continue;
        MeetingLine line{ .start_ms = -1, .end_ms = -1 };
        from_json(*j, line);
        if (!valid(line.start_ms) || !valid(line.end_ms)) continue;
        if (!id_number(line.speaker, 's')) line.speaker.clear();
        out.push_back(std::move(line));
    }
    return out;
}

std::string line_row(const MeetingLine & line) { return to_json(line) + '\n'; }

std::string clean_speaker_name(std::string_view shown) {
    constexpr size_t           kMaxChars = 64;
    constexpr std::string_view kLabels[] = { "you", "them", "speaker", "notes" };
    std::string                out;
    size_t                     chars = 0;
    bool                       space = false, named = false;
    for (size_t i = 0; i < shown.size() && chars < kMaxChars;) {
        const char32_t c = next_char(shown, i);
        if (in(kSpaces, c)) {
            space = chars > 0;
        } else if (!in(kInvisible, c) && c != U'\uFFFD' && !std::u32string_view(U"*`[]<>\\").contains(c)) {
            if (space && chars + 2 > kMaxChars) break;
            if (std::exchange(space, false)) out += ' ', ++chars;
            append(out, c), ++chars;
            named = named || in(kNameChars, c);
        }
    }
    return named && !std::ranges::contains(kLabels, lower(out)) ? out : "";
}

uint32_t id_number(std::string_view id, char prefix) {
    if (id.size() < 2 || id[0] != prefix || id[1] == '0') return 0;
    return parse_number<uint32_t>(id.substr(1)).value_or(0);
}

std::vector<std::string> spoken_words(std::string_view text) {
    const auto same_kind = [](char a, char b) {
        const auto in_word = [](char c) { return is_alnum(c) || static_cast<unsigned char>(c) >= 0x80; };
        return in_word(a) && in_word(b);
    };
    return lower(text) | std::views::chunk_by(same_kind)
         | std::views::filter([](const auto & run) { return is_alnum(*run.begin()) || static_cast<unsigned char>(*run.begin()) >= 0x80; })
         | std::views::transform([](const auto & run) { return std::string(run.begin(), run.end()); }) | std::ranges::to<std::vector>();
}

}  // namespace cex
