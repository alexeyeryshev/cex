#include "receipt.hpp"

#include "../base/files.hpp"

#include <algorithm>
#include <ranges>

namespace cex::router {
namespace {
std::string digest(const Place & p, std::string_view generation, uint64_t ready_ms) {
    Sha256     hash;
    const auto number = [&](uint64_t v) { hash.add({ reinterpret_cast<const char *>(&v), sizeof v }); };  // Little endian, like each Mac.
    hash.add(std::string_view("hex-annotate-ready-v1\0", 22));
    number(p.dir.size()), hash.add(p.dir), number(p.device), number(p.inode), hash.add(generation), number(ready_ms);
    number(p.id.size()), hash.add(p.id), number(p.created_ms);
    return hash.finish();
}
}  // namespace

Receipt issue_receipt(const Place & place, std::string_view generation, uint64_t ready_ms) {
    return { place.id, place.created_ms, ready_ms, std::string(generation), digest(place, generation, ready_ms) };
}
Result<Receipt> parse_receipt(std::string_view text) {
    const auto json = json::parse(text);
    Receipt    r;
    if (!json) return fail("receipt is not valid JSON");
    const auto read = [&](std::string_view key, auto & out) { return json->find(key) && from_json(*json->find(key), out); };
    if (!read("id", r.id)) return fail("receipt id is missing");
    if (!read("created_at_ms", r.created_at_ms)) return fail("receipt created_at_ms is invalid");
    if (!read("ready_at_ms", r.ready_at_ms)) return fail("receipt ready_at_ms is invalid");
    if (!read("generation", r.generation)) return fail("receipt generation is missing");
    if (!read("sha256_hex", r.sha256_hex)) return fail("receipt sha256_hex is missing");
    if (r.sha256_hex.size() != 64 || !std::ranges::all_of(r.sha256_hex, [](char c) { return is_digit(c) || (lower_ascii(c) >= 'a' && lower_ascii(c) <= 'f'); }))
        return fail("receipt sha256_hex must be 64 hex characters");
    return r;
}
bool verify_receipt(const Receipt & r, const Place & place) {
    const std::string expected = digest(place, r.generation, r.ready_at_ms);
    int               diff     = r.sha256_hex.size() != expected.size();
    for (const auto [a, b] : std::views::zip(expected, r.sha256_hex)) diff |= a ^ b;  // The time must not tell how many characters are right.
    return diff == 0;
}

}  // namespace cex::router
