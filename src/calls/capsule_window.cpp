#include "capsule_window.hpp"

namespace cex {
namespace {

using namespace std::chrono_literals;
using ui::Point, ui::Rect, ui::Size;

constexpr float  kMargin = 12;
constexpr double kMemory = 0.08;                    // The last 80 ms of a pull tell the speed.
constexpr float  kFastest = 6000, kSlide = 0.499f;  // Points in a second, and the part of the speed that a page scrolls before it stops.

double seconds() { return std::chrono::duration<double>(Clock::now().time_since_epoch()).count(); }

const ui::Screen & nearest(std::span<const ui::Screen> screens, Point p) {
    return *std::ranges::min_element(screens, {}, [p](const ui::Screen & s) {
        const Rect & r = s.frame;
        return std::hypot(p.x - std::clamp(p.x, r.x, r.right()), p.y - std::clamp(p.y, r.y, r.bottom()));
    });
}

Rect in_corner(Corner corner, Size size, const Rect & visible) {
    const bool right = corner == Corner::top_right || corner == Corner::bottom_right, bottom = corner == Corner::bottom_left || corner == Corner::bottom_right;
    const float x = right ? visible.right() - kMargin - size.w : visible.x + kMargin, y = bottom ? visible.bottom() - kMargin - size.h : visible.y + kMargin;
    // On a small screen, the start of the pill must show.
    return { std::round(std::max(std::min(x, visible.right() - size.w), visible.x)), std::round(std::max(std::min(y, visible.bottom() - size.h), visible.y)), size.w, size.h };
}

}  // namespace

// --- The place ---------------------------------------------------------------------------------------------------

Rect CapsulePlace::pill(Size size) const {
    const auto pixel = [this](float v) { return std::round(v * screen.scale) / screen.scale; };
    return in_corner(corner, size, screen.visible).moved(pixel(x_.value), pixel(y_.value));
}

void CapsulePlace::pull(Point way, double time) {
    if (moments_.empty()) start_ = { x_.value, y_.value };
    std::erase_if(moments_, [time](const Moment & m) { return time - m.time > kMemory; });
    moments_.push_back({ time, way });
    x_ = { start_.x + way.x }, y_ = { start_.y + way.y };
}

// A pointer that waits before the end of the pull does not throw the pill.
Point CapsulePlace::speed(double time) const {
    const auto first = std::ranges::find_if(moments_, [time](const Moment & m) { return time - m.time <= kMemory; });
    if (first == moments_.end() || time - first->time < 0.008) return {};
    const Point way = moments_.back().way - first->way;
    const float scale = std::min(1 / static_cast<float>(time - first->time), kFastest / std::hypot(way.x, way.y));
    return { way.x * scale, way.y * scale };
}

void CapsulePlace::drop(Size size, std::span<const ui::Screen> screens, double time, bool still) {
    const Point from = pill(size).center(), v = speed(time), end{ from.x + kSlide * v.x, from.y + kSlide * v.y };
    moments_.clear();
    if (!screens.empty()) still |= nearest(screens, from).id != nearest(screens, end).id, screen = nearest(screens, end);
    const auto way = [&](Corner c) { return from - in_corner(c, size, screen.visible).center(); };
    corner = std::ranges::min({ Corner::top_left, Corner::top_right, Corner::bottom_left, Corner::bottom_right }, {}, [&](Corner c) {
        const Point left = way(c) + end - from;
        return std::hypot(left.x, left.y);
    });
    x_ = still ? hud::Glide{} : hud::Glide{ way(corner).x, v.x };
    y_ = still ? hud::Glide{} : hud::Glide{ way(corner).y, v.y };
}

bool CapsulePlace::step(float dt) {
    if (!moments_.empty()) return false;
    constexpr float kOmega = hud::kTurn / 0.32f;
    const bool      x = x_.step(0, kOmega, dt), y = y_.step(0, kOmega, dt);
    return x || y;
}

// --- The window --------------------------------------------------------------------------------------------------

CapsuleWindow::CapsuleWindow(SettingsStore & settings, Calls & calls, Meetings & meetings)
    : settings_(settings), calls_(calls), capsule_([&calls](Capsule::Action a) { return calls.act(a).has_value(); }) {
    capsule_.drag = [this](Point distance) { pull(distance); };
    capsule_.drop = [this] { drop(); };
    connections_  = { calls.changed.connect([this] { update(); }), meetings.level.connect([this](float level) {
                         if (window_ && capsule_.hear(level)) window_->redraw();
                     }) };
    update();
}

void CapsuleWindow::update() {
    auto content = calls_.capsule();
    if (!content && !window_) return;
    if (content) {
        capsule_.still  = ui::reduce_motion();
        capsule_.corner = place_.corner = settings_->meeting_capsule_corner;
        capsule_.show(std::move(*content));
    } else {
        capsule_.hide();
        if (press_) drop();
    }
    if (!window_) {
        place_.screen = ui::screen_at(ui::screen_pointer());
        room_         = capsule_.size();
        ui::WindowOptions options{ .kind = ui::WindowOptions::Kind::panel, .title = "Cex Meeting", .frame = frame(), .resizable = false, .clear = true, .shadow = false };
        options.takes_keys         = false;
        options.hidden_in_captures = true;
        window_ = std::make_unique<ui::Window>(std::move(options), [this](ui::Ui & ui) { draw(ui); });
        theme_  = ui::follow_theme(settings_, [this](const ui::Theme & t) { window_->set_theme(t); });
        window_->show(false);
    }
    window_->redraw();
}

void CapsuleWindow::draw(ui::Ui & ui) {
    capsule_.draw(ui);
    if (ui.handling()) return;
    if (!ui.drawing()) {
        // The Dock or a screen can change.
        if (!press_ && std::exchange(second_, int64_t(ui.time())) != int64_t(ui.time())) place_.screen = ui::screen_at(window_->frame().center());
        if (place_.step(std::min(static_cast<float>(ui.time() - std::exchange(time_, ui.time())), 1 / 30.f))) ui.frame_after(0ms);
        // The window grows before the pill, and it shrinks after it.
        const Size to = capsule_.size(), now = capsule_.size_now();
        room_ = capsule_.moving() ? Size{ std::max({ room_.w, to.w, std::ceil(now.w) }), std::max({ room_.h, to.h, std::ceil(now.h) }) } : to;
    } else if (capsule_.gone() || frame() != window_->frame()) {
        on_main([this, alive = alive_.weak()] {  // A view must not move its window while it draws.
            if (!alive.expired()) place();
        });
    }
}

void CapsuleWindow::place() {
    if (capsule_.gone()) theme_ = {}, window_.reset(), place_ = {};
    else if (window_) window_->set_frame(frame());
}
Rect CapsuleWindow::frame() const {
    constexpr auto r = Capsule::kRoom;
    const Rect     pill = place_.pill(room_);
    return { pill.x - r.left, pill.y - r.top, pill.w + r.left + r.right, pill.h + r.top + r.bottom };
}

void CapsuleWindow::pull(Point distance) {
    const Point pointer = ui::screen_pointer();
    if (!press_) press_ = pointer - distance;
    place_.pull(pointer - *press_, seconds());
    window_->redraw();
}
void CapsuleWindow::drop() {
    press_.reset();
    place_.drop(capsule_.size_now(), ui::screens(), seconds(), capsule_.still);
    capsule_.corner = place_.corner;
    settings_.update([this](Settings & s) { s.meeting_capsule_corner = place_.corner; });
    window_->redraw();
}

}  // namespace cex
