#include "bundle.hpp"

#include "../base/cf.hpp"
#include "../base/files.hpp"

#include <Security/Security.h>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

#include <memory>

namespace cex::release {
namespace {

Cf<CFStringRef> cf(std::string_view s) {
    return Cf<CFStringRef>(CFStringCreateWithBytes(nullptr, reinterpret_cast<const UInt8 *>(s.data()), static_cast<CFIndex>(s.size()), kCFStringEncodingUTF8, false));
}
bool equal(CFTypeRef value, std::string_view text) {
    const auto wanted = cf(text);
    return value && wanted && CFEqual(value, wanted.get());
}

// Another updater cannot exchange the folder while this lock exists. The lock belongs to the folder and not to its name.
Fd lock_folder(const std::string & path, FolderId id) {
    Fd          folder(::open(path.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC));
    struct stat st{};
    const bool  locked = folder && ::fstat(folder.fd, &st) == 0 && FolderId{ st.st_dev, st.st_ino } == id && ::flock(folder.fd, LOCK_EX | LOCK_NB) == 0;
    return locked ? std::move(folder) : Fd();
}

}  // namespace

std::optional<FolderId> folder_id(const std::string & path) {
    struct stat st{};
    return ::lstat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode) ? std::optional(FolderId{ st.st_dev, st.st_ino }) : std::nullopt;
}

Checked<> check_bundle(const std::string & bundle, const Feed & feed, std::string_view version) {
    const std::unexpected   unsigned_app(Fault::signature);
    const Cf<CFURLRef>      url(CFURLCreateFromFileSystemRepresentation(nullptr, reinterpret_cast<const UInt8 *>(bundle.data()), static_cast<CFIndex>(bundle.size()), true));
    const auto              rule_text = cf(feed.requirement);
    Cf<SecStaticCodeRef>    code;
    Cf<SecRequirementRef>   rule;
    Cf<CFDictionaryRef>     facts;
    constexpr SecCSFlags    kStrict = kSecCSCheckAllArchitectures | kSecCSCheckNestedCode | kSecCSStrictValidate | kSecCSRestrictSymlinks | kSecCSRestrictSidebandData;
    if (!url || SecStaticCodeCreateWithPath(url.get(), kSecCSDefaultFlags, std::out_ptr(code)) != errSecSuccess) return unsigned_app;
    if (!rule_text || SecRequirementCreateWithString(rule_text.get(), kSecCSDefaultFlags, std::out_ptr(rule)) != errSecSuccess) return unsigned_app;
    if (SecStaticCodeCheckValidity(code.get(), kStrict, rule.get()) != errSecSuccess) return unsigned_app;
    // The signature covers Info.plist, so this is the text that the check saw.
    if (SecCodeCopySigningInformation(code.get(), kSecCSDefaultFlags, std::out_ptr(facts)) != errSecSuccess) return unsigned_app;
    const auto info = static_cast<CFDictionaryRef>(CFDictionaryGetValue(facts.get(), kSecCodeInfoPList));
    if (!info || !equal(CFDictionaryGetValue(info, kCFBundleIdentifierKey), feed.bundle_id)) return std::unexpected(Fault::bundle_id);
    if (!equal(CFDictionaryGetValue(info, CFSTR("CFBundleShortVersionString")), version)) return std::unexpected(Fault::version);
    return {};
}

Checked<Stage> Stage::make(std::string_view archive, const Feed & feed, const Decision & update, const std::string & installed) {
    if (archive.size() != update.archive.size || archive.size() > feed.max_archive) return std::unexpected(Fault::size);
    if (sha256(archive) != update.archive.sha256) return std::unexpected(Fault::digest);
    const auto files = read_archive(archive, feed.bundle);
    if (!files) return std::unexpected(files.error());
    const std::string place = real_path(installed);
    const auto        old   = folder_id(place);
    if (!old || folder_id(installed) != old || file_name(place) != feed.bundle) return std::unexpected(Fault::path);

    Places p{ .folder = std::format("{}/.{}-update-{}-XXXXXXXXXXXX", folder_of(place), feed.app, update.version), .installed = place, .version = update.version, .feed = feed, .installed_id = *old };
    if (!::mkdtemp(p.folder.data())) return std::unexpected(Fault::io);  // Only this user can open the folder.
    p.fresh     = p.folder + "/" + feed.bundle;
    p.folder_id = folder_id(p.folder).value_or(FolderId{});
    Stage stage(std::move(p));
    Places & at = stage.at_;
    if (const auto ok = unpack(*files, at.folder); !ok) return std::unexpected(ok.error());
    at.fresh_id = folder_id(at.fresh).value_or(FolderId{});
    if (const auto ok = check_bundle(at.fresh, feed, update.version); !ok) return std::unexpected(ok.error());
    if (at.fresh_id.disk != old->disk || folder_id(at.fresh) != at.fresh_id || folder_id(place) != old) return std::unexpected(Fault::stale);
    return stage;
}

Stage::~Stage() {
    if (!at_.folder.empty() && folder_id(at_.folder) == at_.folder_id) (void)remove_tree(at_.folder);
}

bool Stage::exchange(const std::string & a, const std::string & b) { return ::renamex_np(a.c_str(), b.c_str(), RENAME_SWAP) == 0; }

Checked<> install(Stage stage, const Stage::Exchange & exchange) {
    Stage::Places & at     = stage.at_;
    const auto      before = [&] { return folder_id(at.installed) == at.installed_id && folder_id(at.fresh) == at.fresh_id; };
    const auto      after  = [&] { return folder_id(at.installed) == at.fresh_id && folder_id(at.fresh) == at.installed_id; };
    const Fd        old_lock = lock_folder(at.installed, at.installed_id), new_lock = lock_folder(at.fresh, at.fresh_id);
    if (!before()) return std::unexpected(Fault::stale);
    if (!old_lock || !new_lock) return std::unexpected(Fault::swap);
    if (const auto ok = check_bundle(at.fresh, at.feed, at.version); !ok) return ok;
    if (!exchange(at.fresh, at.installed)) return std::unexpected(Fault::swap);

    const auto ok = after() ? check_bundle(at.installed, at.feed, at.version) : std::unexpected(Fault::rollback);
    if (ok) return {};
    if (after() && exchange(at.fresh, at.installed) && before()) return ok;
    at.folder.clear();  // Nobody knows which version is where, so nothing is deleted.
    return std::unexpected(Fault::rollback);
}

}  // namespace cex::release
