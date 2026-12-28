#include "huddle.hpp"

#include "../base/text.hpp"

#include <algorithm>

namespace cex {
namespace {

constexpr std::string_view kTile = "huddle-grid-gridcell-", kOwnTile = "huddle-grid-gridcell-self_";

// A person who connects again gets a new tile, but the user id at its end stays.
std::string_view person_id(std::string_view dom_id) {
    const std::string_view all = trim(dom_id);
    if (!all.starts_with(kTile)) return all;
    const size_t           line = all.rfind('_');
    const std::string_view user = line == std::string_view::npos ? std::string_view() : trim(all.substr(line + 1));
    return user.empty() ? all : user;
}
// "View Mira's profile"
std::string_view profile_name(std::string_view label) {
    label = trim(label);
    if (!label.starts_with("View ")) return {};
    for (const std::string_view end : { "'s profile", "’s profile" })
        if (label.ends_with(end)) return label.substr(5, label.size() - 5 - end.size());
    return {};
}
std::string name_on(const HuddleTile & tile) {
    for (const std::string & shown : tile.names)
        if (auto name = clean_speaker_name(shown); !name.empty()) return name;
    auto name = clean_speaker_name(profile_name(tile.title));
    return name.empty() ? clean_speaker_name(profile_name(tile.description)) : name;
}

}  // namespace

CallLook read_tiles(std::span<const HuddleTile> tiles) {
    CallLook out{ .certain = std::ranges::all_of(tiles, [&](const HuddleTile & t) { return t.window == tiles[0].window; }) };
    if (!out.certain) return out;
    std::vector<std::string> speaking;
    bool                     unknown = false;
    for (const HuddleTile & tile : tiles) {
        const std::string id(person_id(tile.dom_id));
        if (id.empty()) {
            unknown |= tile.speaking;
            continue;
        }
        if (tile.speaking && !std::ranges::contains(speaking, id)) speaking.push_back(id);
        auto person = std::ranges::find(out.people, id, &CallLook::Person::id);
        if (person == out.people.end()) person = out.people.insert(person, { .id = id });
        person->self |= tile.dom_id.starts_with(kOwnTile);
        if (person->name.empty()) person->name = name_on(tile);
    }
    // Another person wins over the user, because the user has a track of their own.
    const auto others = std::ranges::stable_partition(speaking, [&](const std::string & id) { return std::ranges::find(out.people, id, &CallLook::Person::id)->self; });
    if (!unknown && (others.size() == 1 || speaking.size() == 1)) out.speaker = speaking.back();
    return out;
}

}  // namespace cex
