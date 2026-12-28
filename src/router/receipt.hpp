// A receipt proves that a folder is the one that Cex finished: it binds the path, the file system, and the annotation.
//
//     const Receipt r = issue_receipt({ .dir = "/a/x.hexannotation", .device = st.st_dev, .inode = st.st_ino, .id = "x", .created_ms = 5 }, "0f3a…", now);
//     if (verify_receipt(r, place)) ...
#pragma once
#include "../base/fields.hpp"

namespace cex::router {

struct Place {
    std::string dir;  // The real path.
    uint64_t    device = 0, inode = 0;
    std::string id;
    uint64_t    created_ms = 0;
};
struct Receipt {
    std::string id;
    uint64_t    created_at_ms = 0, ready_at_ms = 0;
    std::string generation, sha256_hex;
};
Receipt         issue_receipt(const Place & place, std::string_view generation, uint64_t ready_ms);
Result<Receipt> parse_receipt(std::string_view json);
bool            verify_receipt(const Receipt & receipt, const Place & place);

}  // namespace cex::router

namespace cex {
template <> inline constexpr auto kFields<router::Receipt> = std::tuple{
    Field{ "id", &router::Receipt::id }, Field{ "created_at_ms", &router::Receipt::created_at_ms }, Field{ "ready_at_ms", &router::Receipt::ready_at_ms },
    Field{ "generation", &router::Receipt::generation }, Field{ "sha256_hex", &router::Receipt::sha256_hex } };
}  // namespace cex
