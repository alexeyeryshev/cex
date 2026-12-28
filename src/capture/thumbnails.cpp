#include "thumbnails.hpp"

#include "../base/files.hpp"
#include "../ui/glass.hpp"
#include "bitmap.hpp"

namespace cex {
using namespace ui;
namespace {

constexpr float  kRadius = 16, kInset = 24, kGap = 12, kSlide = 14;
constexpr float  kCorner = 24, kPuck = 28;  // The center of a round button from the edges, and its size.
constexpr float  kCover  = 1.3f;            // The blurred copy is larger than the card.
constexpr size_t kMaxCards = 6;

bool  at_left(Corner c) { return c == Corner::top_left || c == Corner::bottom_left; }
bool  at_top(Corner c) { return c == Corner::top_left || c == Corner::top_right; }
Rect  outside(Rect r, Corner c) { return r.moved(at_left(c) ? -kSlide : kSlide, 0); }
Rect  fitted(Size picture, Rect in) {
    const float k = std::min(in.w / std::max(picture.w, 1.f), in.h / std::max(picture.h, 1.f));
    return in.centered({ picture.w * k, picture.h * k });
}
std::string clock(int64_t ms) {
    const auto s = (ms + 999) / 1000;
    return std::format("{}:{:02}", s / 60, s % 60);
}
std::string short_size(int64_t bytes) {
    const double mb = static_cast<double>(bytes) / 1e6;
    return mb < 1 ? std::format("{:.0f} KB", std::max(1.0, std::ceil(mb * 1000))) : mb < 1000 ? std::format("{:.0f} MB", mb) : std::format("{:.1f} GB", mb / 1000);
}

}  // namespace

// --- A card -----------------------------------------------------------------------------------------------------

ThumbnailCard::Look ThumbnailCard::make_look(CapturePreview p) {
    Look       l{ std::move(p), {}, {} };
    const auto picture = l.preview.picture;
    if (!picture) return l;
    const auto blurred = [&](Size s, float sigma) {
        Bitmap b = Bitmap::draw(static_cast<int>(std::ceil(s.w)), static_cast<int>(std::ceil(s.h)), [&](Canvas & c) { c.image({ 0, 0, std::ceil(s.w), std::ceil(s.h) }, picture, 0, Fit::fill); });
        blur(b, sigma);
        return b.image();
    };
    const Rect card{ 0, 0, size.w, size.h }, r = fitted(picture.pixels(), card);
    if (r.w < card.w - 0.5f || r.h < card.h - 0.5f) l.cover = blurred({ card.w * kCover, card.h * kCover }, 14);
    l.soft = blurred({ std::max(r.w * 2, 1.f), std::max(r.h * 2, 1.f) }, 4.8f);
    return l;
}

void ThumbnailCard::act(ThumbnailAction a) {
    if (a == ThumbnailAction::copy) copies_ = true;
    if (action) action(a);
}

void ThumbnailCard::menu(Ui & ui, Point at, bool full) {
    using enum ThumbnailAction;
    const bool movie = capture.kind == CaptureKind::recording;
    const auto item  = [&](std::string title, ThumbnailAction a) {
        return MenuItem{ .title = std::move(title), .action = [this, a, keep = alive_.weak()] {
                            if (!keep.expired()) act(a);
                        } };
    };
    const MenuItem copy_it = item(movie ? "Copy" : "Copy Image", copy), open_it = item(movie ? "Open Video Editor" : "Open in Editor", open), pin_it = item("Pin to Screen", pin);
    std::vector<MenuItem> items = !full ? std::vector{ copy_it, open_it, pin_it } : movie ? std::vector{ open_it, copy_it } : std::vector{ open_it, pin_it, copy_it };
    items.push_back(item("Reveal in Finder", reveal));
    items.push_back(MenuItem::line());
    if (full) items.push_back(item("Dismiss", dismiss));
    items.push_back(item("Move to Trash", trash));
    ui.menu(at, std::move(items));
    menu_ = true;
}

void ThumbnailCard::badge(Canvas & c, float alpha) const {
    const CapturePreview & p    = look.preview;
    const bool             note = capture.kind == CaptureKind::annotation;
    if (!note && (capture.kind != CaptureKind::recording || !p.bytes)) return;
    const std::string first = note ? "Annotation" : clock(p.duration_ms), second = note ? "" : short_size(p.bytes);
    const auto        wide = [](std::string_view s) { return glass::width(s, glass::kBadge); };
    const float       speaker = p.audio ? 18 : 0, w = std::min(16 + speaker + wide(first) + (note ? 0 : 6 + wide(second)), size.w - 50);
    const Rect        r{ size.w - 8 - w, 8, w, 20 };
    const auto        group = c.alpha(alpha);
    c.fill(r, fade(glass::kSmoke, 0.58f), r.h / 2);
    if (p.audio) glass::symbol(c, { r.x + 4, r.y, 21, r.h }, "speaker.wave.2.fill", 9, gray(255, glass::kInk));
    const float x = r.x + 8 + speaker;
    c.text({ x, r.y, r.right() - 7 - x, r.h }, first, glass::kBadge, gray(255, glass::kInk));
    c.text({ x, r.y, r.right() - 8 - x, r.h }, second, glass::kBadge, gray(255, glass::kInk2), Align::right);
}

void ThumbnailCard::buttons(Ui & ui, bool copied) {
    using enum ThumbnailAction;
    const bool  movie = capture.kind == CaptureKind::recording;
    const float right = size.w - kCorner, bottom = size.h - kCorner, reach = 8;
    if (glass::puck(ui, { kCorner, kCorner }, kPuck, "xmark", "Dismiss", 10.5f, false, reach)) act(dismiss);
    if (!movie && glass::puck(ui, { right, kCorner }, kPuck, "pin", "Pin to screen", 12, false, reach)) act(pin);
    if (glass::puck(ui, { size.w / 2, 94 }, 32, movie ? "scissors" : "pencil", movie ? "Open video editor" : "Annotate", 12, false, 6)) act(open);
    if (glass::puck(ui, { kCorner, bottom }, kPuck, "trash", "Move to Trash", 12, true, reach)) act(trash);
    if (movie && glass::puck(ui, { right, bottom }, kPuck, "folder", "Reveal in Finder", 12, false, reach)) act(reveal);
    if (!movie && glass::puck(ui, { right, bottom }, kPuck, "ellipsis", "More", 13, false, reach)) menu(ui, { size.w - 38, size.h - 10 }, false);

    const std::string_view label = copied ? "Copied" : "Copy";
    const auto             pill  = glass::control(ui, { size.w / 2 - 48, 32, 96, 36 }, label, { .fill = glass::Fill::solid, .tooltip = label });
    const float            w     = glass::width(label, glass::kStrong), x = std::round((size.w - 21 - w) / 2);
    glass::symbol(ui.canvas(), { x - 3, pill.rect.y, 20, pill.rect.h }, copied ? "checkmark" : "doc.on.doc", 12, copied ? rgb(0x1b8f45) : pill.ink, Weight::semibold);
    ui.canvas().text({ x + 21, pill.rect.y, w + 1, pill.rect.h }, label, glass::kStrong, pill.ink);
    if (pill.clicked) act(copy);
}

void ThumbnailCard::draw(Ui & ui) {
    Canvas &   c   = ui.canvas();
    const Rect all = ui.bounds();
    if (ui.handling()) menu_ = false;  // The next event comes after the menu.
    if (std::exchange(copies_, false)) copied_until_ = ui.time() + 1.6;
    const double left   = copied_until_ - ui.time();
    const bool   active = (ui.hovers(all) || menu_) && !drags_;
    const float  on     = ui.animate(active, 40);
    if (left > 0) ui.frame_after(std::chrono::milliseconds(static_cast<int>(std::ceil(left * 1000))));

    const auto             shape = c.clip(all, kRadius);
    const CapturePreview & p     = look.preview;
    c.fill(all, ui.theme().dark ? rgb(0x1a1a1c) : rgb(0xf2f2f5));
    if (p.picture) {
        if (look.cover) c.image(all.centered({ all.w * kCover, all.h * kCover }), look.cover, 0, Fit::stretch), c.fill(all, gray(0, 0.26f));
        c.image(all, p.picture);
        if (on > 0) c.image(all, look.soft, 0, Fit::contain, on);
    }
    if (on > 0) c.fill(all, gray(0, 0.35f * on));
    c.border(all, { ui.theme().dark || active || p.picture ? gray(255, 0.24f) : gray(0, 0.12f), 0.5f }, kRadius);
    if (on < 1) badge(c, 1 - on);

    if (ui.event().kind == Event::Kind::right_down && ui.handling() && ui.hovers(all)) ui.take_event(), menu(ui, ui.pointer(), true);
    {
        const auto group = c.alpha(on);
        buttons(ui, left > 0);
    }
    const Touch t = ui.touch(all, { .label = file_name(capture.path), .role = "image" });
    if (t.dragging && !drags_ && ui.host()) ui.host()->drag_files({ capture.path }, fitted(p.picture ? p.picture.pixels() : all.size(), all), p.picture);
    drags_ = t.dragging;
    idle_  = !ui.hovers(all) && !menu_ && !drags_ && left <= 0;
    if (t.clicked && !t.dropped) act(ThumbnailAction::open);
}

// --- The stack --------------------------------------------------------------------------------------------------

Rect thumbnail_frame(Rect v, Corner corner, size_t index) {
    const Size  s    = ThumbnailCard::size;
    const float step = static_cast<float>(index) * (s.h + kGap);
    return { std::round(at_left(corner) ? v.x + kInset : v.right() - kInset - s.w), std::round(at_top(corner) ? v.y + kInset + step : v.bottom() - kInset - s.h - step), s.w, s.h };
}
size_t thumbnail_room(Rect v) {
    const float fits = std::floor((v.h - 2 * kInset + kGap) / (ThumbnailCard::size.h + kGap));
    return static_cast<size_t>(std::clamp(fits, 1.f, static_cast<float>(kMaxCards)));
}

struct ThumbnailStack::Item {
    explicit Item(Thumbnail t) : card(std::move(t)) {}
    ThumbnailCard               card;
    std::unique_ptr<Window>     window;
    std::array<Subscription, 2> theme;
    Timer                       close;
};

ThumbnailStack::ThumbnailStack(SettingsStore & settings, bool windows) : settings_(settings), windows_(windows) {
    changed_ = settings.changed.connect([this](const Settings &) {
        arrange(320ms);
        for (const auto & i : items_) close_later(*i);
    });
}
ThumbnailStack::~ThumbnailStack() = default;

std::vector<std::string> ThumbnailStack::paths() const {
    std::vector<std::string> out;
    for (const auto & i : items_) out.push_back(i->card.capture.path);
    return out;
}

void ThumbnailStack::push(Thumbnail capture) {
    std::erase_if(items_, [&](const auto & i) { return i->card.capture.path == capture.path; });
    if (items_.empty()) visible_ = screen_at(screen_pointer()).visible;
    const Corner corner = settings_->capture_stack_corner;
    const auto   item   = std::make_shared<Item>(capture);
    items_.insert(items_.begin(), item);
    items_.resize(std::min(items_.size(), thumbnail_room(visible_)));

    // The action can delete the card and its window, so it runs after the event.
    item->card.action = [this, i = std::weak_ptr(item)](ThumbnailAction a) {
        on_main([this, keep = alive_.weak(), i, a] {
            const auto item = i.lock();
            if (keep.expired() || !item) return;
            if (a == ThumbnailAction::dismiss || a == ThumbnailAction::trash) remove(item->card.capture.path);
            else if (item->window) item->window->redraw();
            if (action) action(a, item->card.capture);
        });
    };
    if (windows_) {
        const Rect r = outside(thumbnail_frame(visible_, corner, 0), corner).moved(0, at_top(corner) ? -kSlide : kSlide);
        item->window = std::make_unique<Window>(WindowOptions{ .kind = WindowOptions::Kind::panel, .frame = r, .clear = true, .takes_keys = false, .hidden_in_captures = true },
                                                [this, keep = alive_.weak(), i = item.get()](Ui & ui) {
                                                    i->card.draw(ui);
                                                    if (!keep.expired()) close_later(*i);
                                                });
        item->theme = follow_theme(settings_, [w = item->window.get()](const Theme & t) { w->set_theme(t); });
        item->window->set_alpha(0), item->window->show(false), item->window->set_alpha(1, 360ms);
    }
    arrange(360ms);
    close_later(*item);
    start(load(item, std::move(capture)));
}
Task<> ThumbnailStack::load(std::weak_ptr<Item> to, Thumbnail capture) {
    CapturePreview p = co_await load_capture_preview(std::move(capture.path), capture.kind, 480);
    co_await background(Qos::utility);
    auto look = ThumbnailCard::make_look(std::move(p));
    co_await main_thread();
    const auto item = to.lock();
    if (!item) co_return;
    item->card.look = std::move(look);
    if (item->window) item->window->redraw();
}

void ThumbnailStack::remove(const std::string & path) {
    const auto i = std::ranges::find(items_, path, [](const auto & item) -> const std::string & { return item->card.capture.path; });
    if (i == items_.end()) return;
    if (const std::shared_ptr<Item> item = *i; item->window) {
        item->window->set_ignores_mouse(true);
        item->window->set_frame(outside(item->window->frame(), settings_->capture_stack_corner), 180ms), item->window->set_alpha(0, 180ms);
        after(200ms, [item] {});
    }
    items_.erase(i);
    arrange(320ms);
}

void ThumbnailStack::arrange(std::chrono::milliseconds animation) {
    visible_ = screen_at(visible_.center()).visible;  // The Dock can move, and the user can disconnect the screen.
    for (size_t i = 0; i < items_.size(); ++i)
        if (items_[i]->window) items_[i]->window->set_frame(thumbnail_frame(visible_, settings_->capture_stack_corner, i), animation);
}
void ThumbnailStack::close_later(Item & item) {
    if (!settings_->screenshot_auto_close || !item.card.idle()) item.close.stop();
    else if (!item.close) item.close = Timer::once(30s, [&item] { item.card.action(ThumbnailAction::dismiss); });
}

}  // namespace cex
