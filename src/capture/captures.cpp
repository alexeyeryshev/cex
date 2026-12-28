#include "captures.hpp"

#include "../base/files.hpp"
#include "../base/text.hpp"
#include "../system/clipboard.hpp"
#include "editor.hpp"

namespace cex {
namespace {

constexpr size_t kMaxText = 64 * 1024;

bool is_one_of(std::string_view e, std::initializer_list<std::string_view> all) { return std::ranges::contains(all, e); }
void run(Task<> t) { start(std::move(t)); }  // `Captures` has another `start`.

}  // namespace

Captures::Captures(SettingsStore & s, Permissions & p, CaptureSystem system)
    : store(s), settings(s), permissions(p), toast(system.windows), system_(std::move(system)), stack_(s, system_.windows), pins_(system_.windows) {
    if (!system_.allowed) system_.allowed = [&p] { return p.granted(Permission::screen_recording); };
    if (!system_.request) system_.request = [&p] { p.request(Permission::screen_recording); };
    stack_.action = [this](ThumbnailAction a, const Thumbnail & t) { thumbnail(a, t); };
    pins_.copy    = [this](const std::string & path, const ui::Image & picture) {
        if (file_info(path)) return copy(path);
        // The user deleted the file, but the pin still shows the picture.
        if (const auto png = encode({ picture }, ImageFormat::png)) clipboard::copy_image({ reinterpret_cast<const uint8_t *>(png->data()), png->size() });
    };
    pins_.reveal  = [this](const std::string & path) { reveal(path); };
}
Captures::~Captures() = default;

void Captures::set_phase(Phase p) {
    if (phase_ != p) phase_ = p, changed();
}
void Captures::fail_with(std::string message) { note(last_error_ = std::move(message)); }

// --- From the shortcut to the selection -------------------------------------------------------------------------

bool Captures::start(CaptureMode mode) {
    if (!settings->capture_enabled || hooks.annotating()) return false;
    if (phase_ == Phase::shooting) return next_ = mode, true;
    if (phase_ != Phase::idle) return cancel(), true;
    if (hooks.recording()) return mode == CaptureMode::record && hooks.stop_recording();
    if (!allowed()) {
        request_permission();
        fail_with("Grant Screen Recording in System Settings to capture.");
        return false;
    }
    ++run_, last_error_.clear(), space_ = false;
    set_phase(Phase::picking);
    // The screen changes during a countdown, so the frozen picture would be wrong.
    const bool waits = settings->capture_timer_seconds > 0 && mode != CaptureMode::text;
    if (!settings->capture_freeze_screen || !shows_frozen(mode) || waits) return open_picker(mode), true;
    timer_ = Timer::once(120ms, [this, mode] { open_picker(mode); });  // The pictures can come later.
    run(freeze(mode));
    return true;
}

Task<> Captures::freeze(CaptureMode mode) {
    const auto keep   = alive_.weak();
    const int  mine   = run_;
    auto       frozen = co_await system_.freeze();
    if (keep.expired() || mine != run_ || phase_ != Phase::picking) co_return;
    frozen_ = std::move(frozen);
    picker_ ? picker_->set_frozen(frozen_) : open_picker(mode);
}
void Captures::open_picker(CaptureMode mode) {
    timer_.stop();
    if (!system_.windows) return;
    picker_       = std::make_unique<Picker>(Picker::Options{ mode, settings->capture_record_mic, settings->capture_record_sys_audio }, frozen_);
    picker_->done = [this](std::optional<Selection> s) { picked(std::move(s)); };
    if (space_) picker_->key(key::space, 0);
}
void Captures::close_picker() {
    timer_.stop();
    on_main([p = std::move(picker_)] {});  // The picker can be the caller.
}

void Captures::cancel() {
    next_.reset();
    if (phase_ != Phase::picking && phase_ != Phase::countdown) return;
    close_picker(), toast.hide(), frozen_.clear();
    set_phase(Phase::idle);
}
bool Captures::key(KeyCode k, Mods mods, bool repeat) {
    if (picker_) return picker_->key(k, mods, repeat);
    if (phase_ == Phase::picking && k == key::space) return space_ = !space_, true;  // The picker opens soon.
    return (phase_ == Phase::picking || phase_ == Phase::countdown) && k == key::escape && (cancel(), true);
}

void Captures::picked(std::optional<Selection> s) {
    if (phase_ != Phase::picking) return;
    if (!s) return cancel();
    if (picker_) frozen_ = picker_->frozen();  // Some modes drop the pictures.
    close_picker();
    if (s->mode == CaptureMode::text) return run(recognize(*s));
    if (s->mode == CaptureMode::area || s->mode == CaptureMode::screen || s->mode == CaptureMode::window) {
        if (!settings->capture_save_file && !settings->capture_copy_file) return cancel(), fail_with("Enable Save or Copy to capture screenshots.");
        if (settings->capture_timer_seconds <= 0) return run(shoot(*s));
        waiting_ = *s, due_ = Clock::now() + std::chrono::seconds(settings->capture_timer_seconds);
        frozen_.clear();
        set_phase(Phase::countdown);
        return count_down();
    }
    cancel();
    if (!settings->capture_record_save_file && !settings->capture_record_copy_file && !settings->capture_quick_access) return fail_with("Enable Save, Copy, or Quick Access to record screen.");
    hooks.record(*s);
}

void Captures::count_down() {
    const auto left    = due_ - Clock::now();
    const auto seconds = std::chrono::ceil<std::chrono::seconds>(left);
    if (left > 0ns) {
        hooks.annotating() ? toast.hide() : toast.progress(std::format("Capturing in {}s", seconds.count()));
        timer_ = Timer::once(left - (seconds - 1s), [this] { count_down(); });
        return;
    }
    toast.hide();
    hooks.annotating() ? cancel() : run(shoot(waiting_));
}

// --- From the selection to the file or the text -----------------------------------------------------------------

Task<Result<Picture>> Captures::picture_of(ShotTarget target, bool scale_1x) {
    if (!target.window)
        if (auto seen = crop(frozen_, target, scale_1x)) co_return seen;
    co_return co_await system_.shoot(target, scale_1x);
}

Task<> Captures::shoot(Selection s) {
    const auto keep    = alive_.weak();
    const bool save    = settings->capture_save_file, copy = settings->capture_copy_file;
    const auto format  = settings->capture_format;
    const int  quality = settings->capture_jpeg_quality;
    set_phase(Phase::shooting);
    const auto picture = co_await picture_of(s.target, settings->capture_scale_1x);
    if (keep.expired()) co_return;
    std::string path;
    bool        good = picture.has_value();
    if (good) {
        const auto file = save ? store.new_file(CaptureKind::screenshot, format == ImageFormat::jpeg ? "jpg" : "png") : Result<std::string>();
        co_await background();
        const auto data  = encode(*picture, format, quality);
        const bool saved = data && save && file && write_file(*file, *data);
        co_await main_thread();
        if (keep.expired()) co_return;
        good = data && saved == save;
        if (saved) path = *file;
        if (copy && data) good &= saved ? clipboard::copy_file(path) : clipboard::copy_image({ reinterpret_cast<const uint8_t *>(data->data()), data->size() });
    }
    if (!good) fail_with("Screenshot capture failed.");
    if (!path.empty()) add({ path, CaptureKind::screenshot });
    finish();
}

Task<> Captures::recognize(Selection s) {
    const auto keep = alive_.weak();
    set_phase(Phase::shooting);
    const auto picture = co_await picture_of(s.target, false);
    if (keep.expired()) co_return;
    Result<std::string> text;
    if (picture) text = co_await system_.read(picture->image);
    if (keep.expired()) co_return;
    if (!picture && !allowed()) {
        request_permission();
        fail_with("Screen Recording permission required for OCR. Grant access in System Settings → Privacy & Security → Screen Recording.");
    } else if (!picture) {
        fail_with("Could not capture screen area for OCR.");
    } else if (!text) {
        fail_with("Text recognition failed for selection.");
    } else if (trim(*text).empty()) {
        fail_with("No text found in selection.");
    } else {
        const auto part = cut(*text, kMaxText);
        clipboard::copy(part);
        note(std::format("Copied OCR text ({} chars{})", count_chars(part), part.size() < text->size() ? ", truncated" : ""));
    }
    finish();
}

void Captures::finish() {
    frozen_.clear();
    set_phase(Phase::idle);
    if (const auto next = std::exchange(next_, {})) start(*next);
}

// --- Files ------------------------------------------------------------------------------------------------------

std::vector<Capture> Captures::list() {
    auto all = store.list();
    all.append_range(hooks.annotations());
    std::ranges::stable_sort(all, std::greater(), &Capture::modified_ms);
    return all;
}

void Captures::add(Thumbnail capture) {
    if (capture.kind == CaptureKind::recording && settings->capture_record_copy_file) clipboard::copy_file(capture.path, false);
    if (settings->capture_quick_access) stack_.push(std::move(capture));
    store.refresh(), changed();
}

void Captures::open(const std::string & path) {
    const auto type = extension(path);
    // A picture inside of an annotation belongs to its folder.
    if (is_one_of(type, { "png", "jpg", "jpeg", "tif", "tiff", "heic" }) && !path.contains("annotation/")) return run(edit(path));
    is_one_of(type, { "mp4", "mov", "m4v" }) ? hooks.edit_video(path) : reveal(path);
}
Task<> Captures::edit(std::string path) {
    if (editor_ && editor_->path() == path) co_return editor_->show();  // It can have marks that are not saved.
    const auto keep = alive_.weak();
    co_await background();
    const auto picture = load_picture(path);
    co_await main_thread();
    if (keep.expired()) co_return;
    if (!picture) co_return reveal(path);
    editor_         = std::make_unique<shot::Editor>(settings, path, *picture, ui::screen_at(ui::screen_pointer()).scale, system_.windows);
    editor_->pin    = [this](const std::string & png) { pin(png); };
    editor_->reveal = [this](const std::string & file) { reveal(file); };
    editor_->saved  = [this] { changed(); };
    editor_->closed = [this] { on_main([e = std::move(editor_)] {}); };
}

void Captures::copy(const std::string & path) {
    const auto file = file_info(path);
    const bool good = file && (file->folder ? (clipboard::copy(path), true) : clipboard::copy_file(path));
    note(good ? "Copied capture to clipboard" : "Could not copy capture to clipboard");
}
void Captures::trash(const std::string & path) {
    const bool good = store.check_ours(path) && system_.trash(path);
    note(good ? "Moved capture to Trash" : "Could not move capture to Trash");
    if (good) stack_.remove(path), changed();
}
void Captures::reveal_folder() {
    const auto folder = store.root();
    if (make_folders(folder)) reveal(folder);
}

void Captures::thumbnail(ThumbnailAction action, const Thumbnail & capture) {
    const auto & path = capture.path;
    switch (action) {
        case ThumbnailAction::open: return open(path);
        case ThumbnailAction::copy: return copy(path);
        case ThumbnailAction::pin: return pin(path);
        case ThumbnailAction::reveal: return reveal(path);
        case ThumbnailAction::dismiss: return;
        case ThumbnailAction::trash: break;
    }
    if (settings->confirm_quick_access_delete && (path != trash_asked_ || Clock::now() > trash_until_)) {
        trash_asked_ = path, trash_until_ = Clock::now() + 4s;
        stack_.push(capture);  // The card comes back for the second click.
        return note("Click delete again within 4 s to trash capture.");
    }
    trash_asked_.clear();
    trash(path);
}

}  // namespace cex
