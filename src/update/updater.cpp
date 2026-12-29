#include "updater.hpp"

#include "../base/cf.hpp"
#include "../base/files.hpp"
#include "../base/log.hpp"
#include "fetch.hpp"

#include <fcntl.h>
#include <spawn.h>
#include <sys/mount.h>
#include <unistd.h>

#include <cstdlib>

namespace cex {
using release::Decision;
using release::Fault;
using enum UpdateState::Phase;

UpdateLabels labels(const UpdateState & s) {
    std::string channel = s.channel;
    if (!channel.empty()) channel[0] = upper_ascii(channel[0]);
    switch (s.phase) {
        case off:         return {};
        case idle:        return { "Check for Updates…", s.version + " · " + channel, "Check" };
        case checking:    return { "Checking for Updates…", "Checking…", "" };
        case current:     return { "Check for Updates…", "Up to date · " + s.version, "Check" };
        case available:   return { "Update to " + s.next + "…", s.next + " available", "Update", UpdateLabels::accent };
        case downloading: return { "Downloading Update…", "Downloading…", "" };
        case ready:       return { "Restart to Update…", "Ready · " + s.next, "Restart", UpdateLabels::accent };
        case waiting:     return { "Restarting to Update…", "Waiting for idle…", "" };
        case installing:  return { "Installing Update…", "Installing…", "" };
        case failed:      return { "Retry Update Check…", s.error.size() > 28 ? one_line(s.error, 25) : s.error, "Retry", UpdateLabels::danger };
    }
}

UpdateTarget UpdateTarget::this_app() {
    CFBundleRef        app    = CFBundleGetMainBundle();
    const Cf<CFURLRef> folder(CFBundleCopyBundleURL(app));
    const auto         text = [&](CFStringRef key) {
        char       buffer[1024] = "";
        const auto value        = CFBundleGetValueForInfoDictionaryKey(app, key);
        if (value && CFGetTypeID(value) == CFStringGetTypeID()) CFStringGetCString(static_cast<CFStringRef>(value), buffer, sizeof buffer, kCFStringEncodingUTF8);
        return std::string(buffer);
    };
    UpdateTarget t{ .version = text(CFSTR("CFBundleShortVersionString")) };
    char         path[PATH_MAX] = "";
    if (folder && CFURLGetFileSystemRepresentation(folder.get(), true, reinterpret_cast<UInt8 *>(path), sizeof path)) t.bundle = path;
    t.feed.url         = text(CFSTR("CexUpdateURL"));
    t.feed.bundle_id   = text(kCFBundleIdentifierKey);
    t.feed.requirement = release::notarized(t.feed.bundle_id, text(CFSTR("CexUpdateTeam"))).value_or("");
    if (auto channel = text(CFSTR("CexUpdateChannel")); !channel.empty()) t.feed.channel = std::move(channel);
    return t;
}

bool UpdateTarget::replaceable() const {
    if (!release::check(feed) || !release::is_version(version)) return false;
    if (!bundle.starts_with('/') || file_name(bundle) != feed.bundle || bundle.contains("/AppTranslocation/") || bundle.starts_with("/System/")) return false;
    const std::string parent = folder_of(bundle);
    struct statfs     disk{};
    return release::folder_id(bundle) && ::access(bundle.c_str(), W_OK) == 0 && ::access(parent.c_str(), W_OK) == 0 && ::statfs(parent.c_str(), &disk) == 0 && !(disk.f_flags & MNT_RDONLY);
}

Updater::Updater(SettingsStore & settings, Hooks hooks, UpdateTarget target) : hooks_(std::move(hooks)), target_(std::move(target)) {
    if (!target_.replaceable()) return;  // Also without a URL.
    // The bucket stays the same, so a release for a part of the users reaches this Mac at the same percentage each time.
    if (settings->updater_rollout_bucket < 0 || settings->updater_rollout_bucket > 99)
        (void)settings.update([](Settings & s) { s.updater_rollout_bucket = static_cast<int>(::arc4random_uniform(100)); });
    bucket_ = settings->updater_rollout_bucket;
    state_  = { .phase = idle, .version = target_.version, .channel = target_.feed.channel };
    wait(20s);
}

void Updater::wait(std::chrono::nanoseconds time) {
    due_   = false;
    timer_ = Timer::once(time, [this] {
        due_ = true;
        work_ended();
    }, time / 20);
}

void Updater::set(UpdateState::Phase phase) {
    state_.phase = phase;
    changed();
}

// The user sees a problem only after a click. A check in the background is silent.
void Updater::fail(std::string_view message) {
    log("update: {}", message);
    stage_.reset();
    state_.error = manual_ ? message : "";
    set(manual_ ? failed : idle);
    if (manual_) note(state_.error);
}

void Updater::press() {
    manual_ = true;
    switch (state_.phase) {
        case idle:
        case current:
        case failed:    return start(check());
        case available: return start(download());
        case ready:
            set(waiting);
            if (!hooks_.idle()) note("Will install and restart when idle");
            return work_ended();
        default: return;
    }
}

void Updater::work_ended() {
    const bool free = hooks_.idle();
    if (state_.phase == waiting) {
        if (free) return start(install());
        look_ = Timer::once(1s, [this] { work_ended(); }, 100ms);  // Not all jobs tell their end, for example the clipboard after a paste.
        return;
    }
    if (!free || !due_ || (state_.phase != idle && state_.phase != current && state_.phase != failed)) return;
    manual_ = false;
    start(check());
}

Task<std::optional<std::string>> Updater::get(std::string url, uint64_t max_bytes, std::chrono::seconds time) {
    const release::Feed & f = target_.feed;
    return fetch({ .url = std::move(url), .max_bytes = max_bytes, .time = time, .agent = std::format("{}/{}/{}", f.app, f.channel, target_.version), .loopback = f.loopback }, stop_.get_token());
}

// The decision for this app. Nothing after a problem, or if this object is gone.
Task<std::optional<Decision>> Updater::ask() {
    const auto alive = alive_.weak();
    wait(6h);
    const auto text = co_await get(*release::manifest_url(target_.feed), 256 << 10, 60s);
    if (alive.expired()) co_return std::nullopt;
    if (!text) co_return fail(name_of(Fault::download)), std::nullopt;
    Decision d = release::decide(target_.feed, *text, { .version = target_.version, .bucket = bucket_ });
    if (d.action == Decision::reject) co_return fail(d.reason), std::nullopt;
    if (d.action == Decision::none) {
        state_.next.clear();
        set(current);
        if (manual_) note("Cex is up to date");
        co_return std::nullopt;
    }
    state_.next = d.version;
    co_return d;
}

Task<> Updater::check() {
    set(checking);
    const auto alive = alive_.weak();
    if (!co_await ask() || alive.expired()) co_return;
    log("update: version {} is available", state_.next);
    set(available);
    if (manual_) note("Update " + state_.next + " available");
}

// Asks again, because the server can have another version now.
Task<> Updater::download() {
    set(downloading);
    const auto alive = alive_.weak();
    const auto d     = co_await ask();
    if (!d) co_return;
    if (d->archive.size > target_.feed.max_archive) co_return fail(name_of(Fault::size));
    const auto bytes = co_await get(d->archive.url, d->archive.size, 300s);
    if (alive.expired()) co_return;
    if (!bytes) co_return fail(name_of(Fault::download));
    const auto [feed, bundle] = std::pair(target_.feed, target_.bundle);
    co_await background(Qos::utility);
    auto stage = release::Stage::make(*bytes, feed, *d, bundle);
    co_await main_thread();
    if (alive.expired()) co_return;
    if (!stage) co_return fail(name_of(stage.error()));
    stage_.emplace(std::move(*stage));
    log("update: version {} is ready", state_.next);
    set(ready);
    note("Update " + state_.next + " ready to install");
}

Task<> Updater::install() {
    const auto alive = alive_.weak();
    auto       stage = std::move(*stage_);
    stage_.reset();
    set(installing);
    note("Installing update…");
    co_await background();
    const auto done = release::install(std::move(stage));
    co_await main_thread();
    if (alive.expired()) co_return;
    if (!done) co_return fail(done.error() == Fault::rollback ? "Update failed; backup kept" : name_of(done.error()));
    log("update: installed version {}", state_.next);
    open_again_ = true;
    hooks_.quit();
}

void Updater::finish() {
    if (stage_ && hooks_.idle()) (void)release::install(std::move(*stage_));  // Also a normal quit brings the new version.
    stage_.reset();
    if (open_again_) run_after(::getpid(), { target_.opener, target_.bundle });
}

bool run_after(pid_t pid, std::vector<std::string> command) {
    // A shell waits, because macOS does not open a second copy of an app that still runs.
    std::vector<std::string> words = { "/bin/sh", "-c", R"(n=0; while [ $n -lt 150 ] && kill -0 "$1" 2>/dev/null; do sleep 0.2; n=$((n+1)); done; shift; exec "$@")", "sh", std::to_string(pid) };
    std::ranges::move(command, std::back_inserter(words));
    std::vector<char *> args;
    for (std::string & word : words) args.push_back(word.data());
    args.push_back(nullptr);
    char                       path[] = "PATH=/usr/bin:/bin:/usr/sbin:/sbin";
    char *                     environment[] = { path, nullptr };
    posix_spawnattr_t          options;
    posix_spawn_file_actions_t files;
    ::posix_spawnattr_init(&options);
    ::posix_spawn_file_actions_init(&files);
    const Defer free([&] {
        ::posix_spawnattr_destroy(&options);
        ::posix_spawn_file_actions_destroy(&files);
    });
    ::posix_spawnattr_setflags(&options, POSIX_SPAWN_SETSID | POSIX_SPAWN_CLOEXEC_DEFAULT);
    for (const int fd : { 0, 1, 2 }) ::posix_spawn_file_actions_addopen(&files, fd, "/dev/null", O_RDWR, 0);
    pid_t child = 0;
    return ::posix_spawn(&child, args[0], &files, &options, args.data(), environment) == 0;
}

}  // namespace cex
