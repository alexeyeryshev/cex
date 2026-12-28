#include "search.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <ranges>

namespace cex {
namespace {

// "planning" and "planned" have the stem "plann".
std::string_view stem(std::string_view word) {
    constexpr std::pair<std::string_view, size_t> kEndings[] = { { "ing", 7 }, { "tion", 6 }, { "ment", 6 }, { "ed", 6 }, { "es", 6 }, { "s", 5 } };
    for (const auto & [ending, min_size] : kEndings)
        if (word.size() >= min_size && word.ends_with(ending) && !word.ends_with("ss")) return word.substr(0, word.size() - ending.size());
    return word;
}

bool one_edit(std::string_view a, std::string_view b) {
    if (a.size() > b.size()) std::swap(a, b);
    if (b.size() - a.size() > 1) return false;
    const auto same = static_cast<size_t>(std::ranges::mismatch(a, b).in1 - a.begin());
    if (a.size() < b.size()) return a.substr(same) == b.substr(same + 1);
    return same == a.size() || a.substr(same + 1) == b.substr(same + 1);
}

bool matches(std::string_view query, std::string_view word, bool fuzzy) {
    const auto q = stem(query), w = stem(word);
    if (q == w || (query.size() >= 3 && word.starts_with(query))) return true;
    return fuzzy && query.size() >= 5 && word.size() >= 5 && (one_edit(query, word) || (q.size() >= 4 && w.size() >= 4 && one_edit(q, w)));
}

std::string snippet(std::string_view text, size_t max_bytes) {
    std::string line = join(split_words(text), " ");
    return line.size() <= max_bytes ? line : std::string(trim(cut(line, max_bytes - 3))) + "…";
}

}  // namespace

void MeetingIndex::add(Passage passage, std::string_view text) {
    const auto at = static_cast<uint32_t>(passages_.size());
    for (auto & word : spoken_words(text)) {
        auto & uses = words_[std::move(word)];
        if (uses.empty() || uses.back().passage != at) uses.push_back({ .passage = at });
        ++uses.back().count;
        ++passage.words;
    }
    total_words_ += passage.words;
    if (passage.words) passages_.push_back(std::move(passage));
}

void MeetingIndex::add(const Meeting & m, std::span<const MeetingLine> lines) {
    const size_t      n = meetings_.size();
    const std::string title(m.shown_title()), about = std::format("{} {} {}", title, m.app, m.notes ? m.notes->summary : "");
    meetings_.emplace_back(m.id, title);
    add({ .meeting = n, .speaker = "Summary", .snippet = snippet(about, 140) }, about);
    for (const auto & t : meeting_turns(m, lines, 60)) add({ .meeting = n, .speaker = t.label, .snippet = snippet(t.text, 160), .start_ms = t.start_ms, .end_ms = t.end_ms }, t.text);
}

std::vector<MeetingHit> MeetingIndex::search(std::string_view query, bool fuzzy, size_t limit) const {
    const size_t       n       = passages_.size();
    const float        average = static_cast<float>(total_words_) / static_cast<float>(std::max<size_t>(n, 1));
    std::vector<float> scores(n);
    for (const auto & token : spoken_words(query)) {
        std::vector<uint32_t> counts(n);
        for (const auto & [word, uses] : words_)
            if (matches(token, word, fuzzy))
                for (const auto & use : uses) counts[use.passage] += use.count;
        const auto  found  = static_cast<double>(n) - static_cast<double>(std::ranges::count(counts, 0u));
        const float rarity = static_cast<float>(std::log(1 + (static_cast<double>(n) - found + 0.5) / (found + 0.5)));
        for (const auto & [score, count, passage] : std::views::zip(scores, counts, passages_))
            if (const auto c = static_cast<float>(count); count) score += rarity * (c * 2.2f / (c + 1.2f * (0.25f + 0.75f * (static_cast<float>(passage.words) / average))));
    }

    std::vector<MeetingHit> hits;
    for (const auto & [score, p] : std::views::zip(scores, passages_)) {
        const auto & [id, title] = meetings_[p.meeting];
        if (score > 0) hits.push_back({ id, title, p.speaker, p.start_ms, p.end_ms, static_cast<int64_t>(std::floor(score * 1000 + 0.5f)), p.snippet });
    }
    std::ranges::stable_sort(hits, std::greater{}, [](const MeetingHit & h) { return std::pair(h.score, std::string_view(h.meeting_id)); });
    if (hits.size() > limit) hits.resize(limit);
    return hits;
}

}  // namespace cex
