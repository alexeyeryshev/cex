// Checks an app bundle, and puts it in the place of the installed one.
//
//     auto stage = Stage::make(archive_bytes, feed, decision, "/Applications/Cex.app");   // In "/Applications/.cex-update-0.3.0-…".
//     if (stage) if (const auto ok = install(std::move(*stage)); !ok) show(name_of(ok.error()));
//
// These functions read the whole app some times, so they run on a background thread.
#pragma once
#include "archive.hpp"

#include <sys/types.h>

namespace cex::release {

// The identity of a folder. It stays the same when the folder gets another name.
struct FolderId {
    dev_t disk = 0;
    ino_t file = 0;
    bool  operator==(const FolderId &) const = default;
};
std::optional<FolderId> folder_id(const std::string & path);  // Nothing for a link or a file.

// The signature of all files must be valid, and the app must have the right id and version.
Checked<> check_bundle(const std::string & bundle, const Feed & feed, std::string_view version);

// A new version that is ready, on the same disk as the installed one. The destructor deletes its folder.
class Stage : NoCopy {
  public:
    // The bytes must have the checksum of the decision. They stay in memory, so nobody can change them after this check.
    static Checked<Stage> make(std::string_view archive, const Feed & feed, const Decision & update, const std::string & installed);
    Stage(Stage && o) noexcept : at_(std::exchange(o.at_, {})) {}
    ~Stage();
    [[nodiscard]] const std::string & folder() const { return at_.folder; }

    // Exchanges two folders in one step. The tests replace it.
    using Exchange = Fn<bool(const std::string & a, const std::string & b)>;
    static bool exchange(const std::string & a, const std::string & b);

  private:
    struct Places {
        std::string folder, fresh, installed, version;
        Feed        feed;
        FolderId    folder_id, fresh_id, installed_id;
    };
    explicit Stage(Places p) : at_(std::move(p)) {}
    friend Checked<> install(Stage stage, const Exchange & exchange);
    Places           at_;
};
// Exchanges the two versions, and checks the new one again in its place. After an error the old version is back.
// Only `Fault::rollback` means that this was not possible. Then both versions stay on the disk.
Checked<> install(Stage stage, const Stage::Exchange & exchange = Stage::exchange);

}  // namespace cex::release
