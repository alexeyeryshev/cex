// The files of the router, in the folder "annotation-router" next to the captures:
//
//     config.json                      The rules and the settings.
//     log.jsonl                        One line for each delivery, without secrets.
//     retries/ID.json                  Deliveries that failed.
//     undo/ID.json                     Deliveries that the user can take back for some seconds.
//     deliveries/ID.hex-annotate-v1    Receipts.
//
// Only this user can read them. A link in place of a folder or a file is an error, because it can point to a file of
// somebody else. A `State` is only a path, so a copy is cheap and any thread can use it.
#pragma once
#include "opencode.hpp"

namespace cex::router {

// One delivery.
struct Record {
    std::string capture_id, bundle_dir, session, title, via;
    int64_t     sent_at_ms = 0, undo_until_ms = 0;
    std::string status;  // "sent" or "retry".
};

class State {
  public:
    explicit State(std::string folder) : folder_(std::move(folder)) {}

    [[nodiscard]] bool   configured() const;  // The user has a configuration file.
    [[nodiscard]] Config config() const;      // The defaults for a missing or damaged file.
    bool                 save(const Config & config) const;

    void log(const Record & about, std::string_view action, std::string_view detail, int64_t now) const;

    [[nodiscard]] std::vector<Record> retries() const;  // Oldest first.
    bool                              save_retry(const Record & r) const { return save("retries", r); }
    bool                              remove_retry(std::string_view id) const;
    [[nodiscard]] bool                has_retry(std::string_view id) const;
    bool                              save_undo(const Record & r) const { return save("undo", r); }
    // The record of a delivery, only once. The errors are "gone" and "too-old".
    Result<Record> take_undo(std::string_view id, int64_t now) const;

    bool save_receipt(const Parcel & parcel, int64_t now) const;

  private:
    [[nodiscard]] std::string path(std::string_view folder, std::string_view id) const;  // Empty for an id that is not a file name.
    [[nodiscard]] bool        open(std::string_view folder) const;
    bool                      save(std::string_view folder, const Record & r) const;

    std::string folder_;
};

std::string redact(std::string_view text);  // Hides passwords, tokens, and keys.

}  // namespace cex::router

namespace cex {
template <> inline constexpr auto kFields<router::Record> = std::tuple{
    Field{ "capture_id", &router::Record::capture_id }, Field{ "bundle_dir", &router::Record::bundle_dir }, Field{ "session", &router::Record::session },
    Field{ "title", &router::Record::title }, Field{ "via", &router::Record::via }, Field{ "sent_at_ms", &router::Record::sent_at_ms },
    Field{ "undo_until_ms", &router::Record::undo_until_ms }, Field{ "status", &router::Record::status } };
}  // namespace cex
