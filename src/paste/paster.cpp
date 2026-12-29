#include "paster.hpp"

#include "../base/files.hpp"
#include "../base/text.hpp"

#include <algorithm>
#include <array>

namespace cex {
namespace {

constexpr auto   kBetweenPastes = 80ms;  // Some apps read the clipboard more than one time.
constexpr auto   kActivation    = 500ms;
constexpr auto   kRestore = 500ms, kSlowApp = 1500ms;
constexpr auto   kSlowCopy   = 300ms;  // The app that owns the old clipboard already had the time of the dictation.
constexpr size_t kMaxWaiting = 8, kMostTyped = 1000;
constexpr size_t kMostTogether = 20;  // Bytes of one key press. macOS cuts a text off after 20 UTF-16 units, and UTF-8 never has fewer bytes than that.

// These apps read our ⌘V as a "v", so they get the text key by key. One key press is one letter for them.
bool is_remote_desktop(std::string_view bundle_id) {
    constexpr std::array<std::string_view, 3> kApps{ "com.microsoft.rdc.macos", "com.microsoft.windowsapp", "com.apple.ScreenSharing" };
    return std::ranges::any_of(kApps, [&](auto app) { return equal_ascii(app, bundle_id); });
}
// How much of a text the app got: nothing without the accessibility permission, or a part if the user selected another app.
enum class Typed { nothing, part, all };
Task<Typed> type(PasteHost & host, std::string text, AppInfo to, Alive::Weak job) {
    const bool one_by_one = is_remote_desktop(to.bundle_id);
    co_await sleep(50ms);
    for (std::string_view rest = text; !rest.empty(); co_await sleep(4ms)) {
        if (job.expired() || host.front_app() != to) co_return Typed::part;
        size_t         n        = 0;
        const char32_t first    = next_char(rest, n);
        const bool     new_line = first == '\n' || first == '\r';
        if (rest.starts_with("\r\n")) n = 2;
        if (!one_by_one && !new_line) n = cut(rest.substr(0, rest.find_first_of("\r\n")), kMostTogether).size();
        if (!(new_line ? host.press(key::enter, mod::shift) : host.type(rest.substr(0, n)))) co_return Typed::nothing;
        rest.remove_prefix(n);
    }
    co_return Typed::all;
}

Task<bool> bring_to_front(PasteHost & host, std::string app) {
    if (host.front_app().bundle_id == app) co_return true;
    const Later<bool> there;
    const auto        on_front = host.on_front_app([&](const AppInfo & now) {
        if (now.bundle_id == app) there.set(true);
    });
    if (!host.activate(app)) co_return false;
    after(kActivation, [there] { there.set(false); });
    co_return co_await there;
}

}  // namespace

void Paster::remember() {
    const auto now = clipboard::change_count();
    if (now == count_) return;
    before_ = clipboard::Snapshot::take();
    count_  = now;
}
void Paster::forget() {
    before_.reset();
    ours_.reset();
    count_ = -1;
}
void Paster::copy(const Paste & p) {
    if (p.file.empty()) clipboard::copy(p.text);
    else clipboard::copy_file(p.file);
    forget();
}

void Paster::cancel() {
    jobs_.clear();
    if (!ours_) forget();
}
void Paster::paste(Paste p) {
    if (jobs_.size() > kMaxWaiting) jobs_.erase(std::next(jobs_.begin()));
    jobs_.emplace_back(std::move(p));
    if (jobs_.size() == 1) start_next();
}
void Paster::start_next() {
    if (!jobs_.empty()) start(run(std::move(jobs_.front().paste), jobs_.front().alive.weak()));
}

// If `job` expires during a wait, somebody cancelled the paste or destroyed this object.
Task<> Paster::run(Paste p, Alive::Weak job) {
    if (ours_) {
        const auto free = ours_->free;
        if (const auto wait = co_await free + kBetweenPastes - Clock::now(); wait > 0ns) co_await sleep(wait);
        if (job.expired()) co_return;
    }
    const bool there = p.app.empty() || co_await bring_to_front(host_, p.app);
    if (job.expired()) co_return;

    const auto done = std::move(p.done);
    Result<>   result;
    if (!p.file.empty() && !file_info(p.file)) result = fail("The file is gone");  // The clipboard does not change.
    else if (!there) copy(p), result = fail("Copied (could not return to app)");
    else if (p.clipboard == Paste::Clipboard::only) copy(p);
    else result = co_await send(std::move(p), job);
    if (job.expired()) co_return;
    jobs_.pop_front();
    start_next();
    if (done) done(std::move(result));
}

Task<Result<>> Paster::send(Paste p, Alive::Weak job) {
    remember();
    co_await before_->complete(kSlowCopy);
    if (job.expired()) co_return {};
    remember();  // The user can copy something during the wait.
    const bool safe = co_await before_->complete();

    ours_ = std::make_shared<Ours>(std::move(p));
    const auto   ours  = std::weak_ptr(ours_);
    const auto & paste = ours_->paste;
    const bool   text  = paste.file.empty();
    ours_->typed       = !safe && text && paste.clipboard == Paste::Clipboard::restore && paste.text.size() <= kMostTyped && paste.text.find_first_of("\r\n") == std::string::npos;
    if (!text) clipboard::copy_file(paste.file);
    else if (!ours_->typed) clipboard::copy_transient(paste.text, [ours] {
        if (const auto o = ours.lock()) o->taken = true, o->free.send(Clock::now());
    });
    count_ = ours_->count = clipboard::change_count();

    bool allowed = true;
    if (const AppInfo to = host_.front_app(); ours_->typed || (text && is_remote_desktop(to.bundle_id))) {
        const Typed typed = co_await type(host_, paste.text, to, job);
        if (ours.expired()) co_return {};
        ours_->taken = typed == Typed::all;
        ours_->free.set(Clock::now());
        allowed = typed != Typed::nothing;
    } else {
        allowed = host_.press(key::v, mod::cmd);
    }
    if (!allowed) {
        copy(Paste(std::move(ours_->paste)));
        co_return fail("Copied (allow Cex in Privacy & Security)");
    }
    start(give_back(ours));
    co_return {};
}

// If `ours` expires during a wait, a newer paste came, and that one gives the clipboard back.
Task<> Paster::give_back(std::weak_ptr<Ours> ours) {
    const auto app_is_slow = [&] {
        const auto o = ours.lock();
        return o && !o->taken && o->paste.clipboard == Paste::Clipboard::restore && o->is_there();
    };
    co_await sleep(kRestore);
    // Nobody tells when an app took a file.
    if (const auto o = ours.lock(); o && !o->paste.file.empty()) o->free.set(Clock::now());
    if (app_is_slow()) co_await sleep(kSlowApp);
    const auto o = ours.lock();
    if (!o) co_return;
    if (!o->typed && o->is_there()) {
        if (o->paste.clipboard == Paste::Clipboard::keep) copy(o->paste);
        else if (!o->taken && o->paste.file.empty()) host_.keep_on_clipboard(o->paste.text);
        else before_->restore();
    }
    // If the user copied something after this paste, the next dictation can already have a copy of it.
    if (count_ == o->count) forget();
    ours_.reset();
}

}  // namespace cex
