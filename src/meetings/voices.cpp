#include "voices.hpp"

#include <algorithm>
#include <ranges>

namespace cex {
namespace {

constexpr auto    kSlowLook = 600ms;  // After a slower answer, nobody knows the moment that it shows.
constexpr int64_t kReach    = 750;    // Two looks tell about the time between them only if they are this close.
constexpr int64_t kBreath   = 1'250;

}  // namespace

void MeetingVoices::add(const CallLook & look, int64_t at_ms) {
    const auto find = [this](const std::string & id) { return std::ranges::find(people_, id, [](const Person & p) -> auto & { return p.shown.id; }); };
    int        who  = kDoubt;
    if (look.certain) {
        if (look.people.empty()) return;
        for (const auto & shown : look.people) {
            auto person = find(shown.id);
            if (person == people_.end()) person = people_.insert(person, { .shown = { .id = shown.id } });
            person->shown.self = shown.self;
            if (auto name = clean_speaker_name(shown.name); !name.empty()) person->shown.name = std::move(name);
        }
        const auto speaker = find(look.speaker);
        if (speaker == people_.end() && !look.speaker.empty()) return;
        if (look.took <= kSlowLook) who = speaker == people_.end() || speaker->shown.self ? kNobody : static_cast<int>(speaker - people_.begin());
    }
    at_ms = moments_.empty() ? at_ms : std::max(at_ms, moments_.back().at_ms);
    moments_.push_back({ at_ms, who });
    if (who < 0) return;

    // A short silence between two looks at the same speaker is a breath.
    for (size_t i = moments_.size() - 1; i > 0; --i) {
        const auto & before = moments_[i - 1];
        if (moments_[i].at_ms - before.at_ms > kReach || at_ms - before.at_ms > kBreath) return;
        if (before.who == kNobody) continue;
        if (before.who == who) std::ranges::fill(moments_ | std::views::drop(i) | std::views::transform(&Moment::who), who);
        return;
    }
}

int MeetingVoices::speaker_of(const MeetingLine & line) const {
    const auto remote = [](const Person & p) { return !p.shown.self; };
    if (std::ranges::count_if(people_, remote) == 1) return static_cast<int>(std::ranges::find_if(people_, remote) - people_.begin());

    const int64_t length = line.end_ms - line.start_ms, middle = line.start_ms + length / 2;
    int64_t       held = 0, covered = 0;
    int           speaker        = kNobody;
    bool          middle_covered = false;
    // Each pair of looks tells about the time between them.
    for (auto b = std::ranges::upper_bound(moments_, line.start_ms, {}, &Moment::at_ms); b != moments_.end(); ++b) {
        if (b == moments_.begin()) continue;
        const auto a = std::prev(b);
        if (a->at_ms > line.end_ms) break;
        const bool    at_middle = a->at_ms <= middle && middle < b->at_ms;
        const int64_t overlap   = std::min(b->at_ms, line.end_ms) - std::max(a->at_ms, line.start_ms);
        if ((overlap <= 0 && !(length == 0 && at_middle)) || b->at_ms - a->at_ms > kReach) continue;
        for (const int who : { a->who, b->who }) {
            if (who == kNobody) continue;
            if (who == kDoubt || (speaker != kNobody && speaker != who)) return kDoubt;
            speaker = who;
        }
        if (a->who == b->who && a->who != kNobody) held += std::max<int64_t>(1, overlap);
        covered += overlap;
        middle_covered |= at_middle;
    }
    return held > 0 && middle_covered && (length == 0 || covered * 2 > length) ? speaker : kDoubt;
}

// Connects a person with a speaker of the meeting. The connection stays, also if the user gives another name to the speaker.
void MeetingVoices::bind(Meeting & m, Person & person, const std::string & old) {
    const auto is_free = [this](const std::string & id) { return !std::ranges::contains(people_, id, &Person::speaker); };
    if (m.speaker(old) && is_free(old)) {
        person.speaker = old;
        return;
    }
    const auto same = std::ranges::find_if(m.speakers, [&](const MeetingSpeaker & s) { return s.from == NameSource::call_app && s.name == person.shown.name && is_free(s.id); });
    person.speaker  = same != m.speakers.end() ? same->id : m.add_speaker(person.shown.name, NameSource::call_app);
}

bool MeetingVoices::name(Meeting & m, std::span<MeetingLine> lines) {
    if (people_.empty()) return false;
    const auto before  = m.speakers;
    bool       changed = false;
    for (auto & line : lines) {
        if (line.track != MeetingTrack::system) continue;
        std::string id;
        if (const int who = speaker_of(line); who >= 0 && !people_[static_cast<size_t>(who)].shown.name.empty()) {
            auto & person = people_[static_cast<size_t>(who)];
            if (person.speaker.empty()) bind(m, person, line.speaker);
            m.name_speaker(person.speaker, person.shown.name, NameSource::call_app);
            id = person.speaker;
        }
        changed |= id != line.speaker;
        line.speaker = std::move(id);
    }
    return changed || m.speakers != before;
}

}  // namespace cex
