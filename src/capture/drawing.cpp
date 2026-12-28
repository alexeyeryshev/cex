#include "drawing.hpp"

namespace cex::shot {
namespace {

constexpr size_t kMaxMarks = 1024, kMaxPoints = 1500, kMaxUndo = 64;
constexpr int    kMoveCrop = 8;

float distance(Point a, Point b) { return std::hypot(a.x - b.x, a.y - b.y); }
float distance(Point p, Point a, Point b) {  // To a line between two points.
    const Point v = b - a, d = p - a;
    const float length = v.x * v.x + v.y * v.y, t = length > 1e-6f ? std::clamp((d.x * v.x + d.y * v.y) / length, 0.f, 1.f) : 0;
    return distance(p, { a.x + v.x * t, a.y + v.y * t });
}
Rect between(Point a, Point b) { return { std::min(a.x, b.x), std::min(a.y, b.y), std::abs(b.x - a.x), std::abs(b.y - a.y) }; }
bool near(Point a, Point b, float reach) { return std::abs(a.x - b.x) <= reach && std::abs(a.y - b.y) <= reach; }

// The number of the handle at a point, or -1. A line has its two ends, and an area has its corners from the top left.
int handle_at(const Mark & m, Point p, float reach) {
    if (m.tool == Tool::line || m.tool == Tool::arrow) return distance(p, m.points.front()) <= reach ? 0 : distance(p, m.points.back()) <= reach ? 1 : -1;
    if (m.tool != Tool::shape && m.tool != Tool::redact && m.tool != Tool::spotlight) return -1;
    const Rect  r         = bounds(m, 1);
    const Point corners[] = { { r.x, r.y }, { r.right(), r.y }, { r.right(), r.bottom() }, { r.x, r.bottom() } };
    for (int i = 0; i < 4; ++i)
        if (near(p, corners[i], reach)) return i;
    return -1;
}
int crop_handle_at(Rect r, Point p, float reach) {
    const Point m         = r.center();
    const Point handles[] = { { r.x, r.y }, { m.x, r.y }, { r.right(), r.y }, { r.right(), m.y }, { r.right(), r.bottom() }, { m.x, r.bottom() }, { r.x, r.bottom() }, { r.x, m.y } };
    for (int i = 0; i < 8; ++i)
        if (near(p, handles[i], reach)) return i;
    return r.contains(p) ? kMoveCrop : -1;
}

}  // namespace

ui::Font font_of(const Style & s, float scale) {
    const bool mono = s.lettering == Lettering::mono || s.lettering == Lettering::mono_label, rounded = s.lettering == Lettering::rounded;
    return { .size = std::max(static_cast<float>(s.size) * scale, 4.f), .weight = mono || rounded ? ui::Weight::semibold : ui::Weight::bold, .mono = mono, .rounded = rounded };
}
float step_radius(const Style & s, float scale) { return (11 + 0.9f * static_cast<float>(std::clamp(s.size, 1, 24))) * scale; }

Rect bounds(const Mark & m, float scale) {
    const Point p = m.points.front();
    if (m.tool == Tool::step) return Rect{ p.x, p.y, 0, 0 }.inset(-step_radius(m.style, scale));
    if (m.tool == Tool::text) {
        const float size = static_cast<float>(m.style.size) * scale;
        const Rect  text{ p.x, p.y, m.text.empty() ? size * 0.6f : ui::text_width(m.text, font_of(m.style, scale)), size * 1.25f };
        const float side = m.style.lettering == Lettering::pill ? 0.56f : 0.32f;
        if (!has_background(m.style.lettering)) return text;
        return { text.x - size * side, text.y - size * 0.15f, text.w + 2 * size * side, text.h + size * 0.3f };
    }
    Point low = p, high = p;
    for (const Point q : m.points) low = { std::min(low.x, q.x), std::min(low.y, q.y) }, high = { std::max(high.x, q.x), std::max(high.y, q.y) };
    return between(low, high);
}

bool hits(const Mark & m, Point p, float scale) {
    const float reach = 7 * scale;
    if (m.tool == Tool::step) return distance(p, m.points[0]) <= step_radius(m.style, scale) + 4 * scale;
    if (m.tool != Tool::pen && m.tool != Tool::line && m.tool != Tool::arrow) {
        const Rect r = bounds(m, scale);
        return Rect{ r.x - reach, r.y - reach, r.w + 2 * reach, r.h + 2 * reach }.contains(p);
    }
    if (m.points.size() == 1) return distance(p, m.points[0]) <= reach;
    for (size_t i = 1; i < m.points.size(); ++i)
        if (distance(p, m.points[i - 1], m.points[i]) <= reach + static_cast<float>(m.style.size) * scale / 2) return true;
    return false;
}

Rect drag_crop(Rect r, Point from, Point to, int handle, Size picture) {
    if (handle == kMoveCrop) {
        r = r.moved(to.x - from.x, to.y - from.y);
    } else {
        Point a{ r.x, r.y }, b{ r.right(), r.bottom() };
        if (handle == 0 || handle >= 6) a.x = to.x;
        if (handle >= 2 && handle <= 4) b.x = to.x;
        if (handle <= 2) a.y = to.y;
        if (handle >= 4 && handle <= 6) b.y = to.y;
        r = between(a, b);
    }
    // Whole pixels inside the picture.
    const float w = std::clamp(std::round(r.w), std::min(4.f, picture.w), picture.w), h = std::clamp(std::round(r.h), std::min(4.f, picture.h), picture.h);
    return { std::clamp(std::round(r.x), 0.f, picture.w - w), std::clamp(std::round(r.y), 0.f, picture.h - h), w, h };
}

// --- The document -----------------------------------------------------------------------------------------------

Drawing::Drawing(Size picture, float pixels) : size(picture), scale(pixels) {
    styles_[std::to_underlying(Tool::highlight)].color = 0xffdc00;
    styles_[std::to_underlying(Tool::text)].size       = 24;
}

void Drawing::save() {
    if (undo_.size() == kMaxUndo) undo_.erase(undo_.begin());
    undo_.push_back(now_);
    redo_.clear();
}
bool Drawing::travel(std::vector<State> & from, std::vector<State> & to) {
    if (from.empty()) return false;
    let_go();
    to.push_back(std::exchange(now_, std::move(from.back())));
    from.pop_back();
    return true;
}

void Drawing::pick(Tool t) {
    tool = t;
    let_go();
    if (t != Tool::select) now_.selected = -1;
}
Tool Drawing::styled_tool() const { return tool == Tool::select && selected() ? selected()->tool : tool; }
const Style & Drawing::style() const { return selected() ? selected()->style : styles_[std::to_underlying(tool)]; }
void Drawing::set_style(const Style & s, bool step) {
    if (!selected()) return void(styles_[std::to_underlying(tool)] = s);
    if (step) save();
    Mark m  = *selected();
    m.style = s;
    replace(now_.selected, std::move(m));
}

int Drawing::mark_at(Point p) const {
    for (auto i = std::ssize(now_.marks); i-- > 0;)
        if (hits(*now_.marks[static_cast<size_t>(i)], p, scale)) return static_cast<int>(i);
    return -1;
}

void Drawing::add(Mark m) {
    if (now_.marks.size() >= kMaxMarks) return;
    save();
    now_.selected = -1;
    now_.marks.push_back(std::make_shared<const Mark>(std::move(m)));
}
void Drawing::set_text(int mark, std::string text) {
    Mark m = *now_.marks[static_cast<size_t>(mark)];
    if (m.text == text) return;
    save();
    m.text = std::move(text);
    replace(mark, std::move(m));
}
void Drawing::set_dim(int percent, bool step) {
    if (step) save();
    now_.dim = percent;
}
void Drawing::erase(int mark) {
    if (mark < 0) return;
    let_go();
    save();
    now_.marks.erase(now_.marks.begin() + mark);
    if (now_.selected == mark) now_.selected = -1;
    else if (now_.selected > mark) --now_.selected;
}
void Drawing::set_crop(std::optional<Rect> crop) {
    save();
    now_.crop = crop;
}
void Drawing::set_backdrop(int index) {
    save();
    now_.backdrop = index;
}
void Drawing::clear() {
    if (now_.marks.empty() && !now_.crop && !now_.backdrop) return;
    let_go();
    save();
    now_ = { .dim = now_.dim };
}

// --- The pointer ------------------------------------------------------------------------------------------------

void Drawing::press(Point p, float fit) {
    start_ = p, saved_ = false, grip_ = Grip::none;
    fit    = std::max(fit, 0.05f);
    if (tool == Tool::crop) {
        grip_ = Grip::crop, handle_ = crop_handle_at(area(), p, 10 / fit), start_rect_ = area();
        if (handle_ < 0) handle_ = 4, start_rect_ = { p.x, p.y, 0, 0 };  // Outside of the crop, a drag makes a new one.
    } else if (tool == Tool::select) {
        if (selected() && (handle_ = handle_at(*selected(), p, 8 / fit)) >= 0) {
            grip_ = Grip::resize;
        } else {
            now_.selected = mark_at(p);
            if (selected()) grip_ = Grip::move;
        }
        if (selected()) start_mark_ = now_.marks[static_cast<size_t>(now_.selected)], start_rect_ = bounds(*start_mark_, scale);
    } else if (tool == Tool::step) {
        int next = 1;
        for (const auto & m : now_.marks) next = std::max(next, m->number + 1);
        add({ .tool = tool, .points = { p }, .style = style(), .number = next });
    } else if (tool != Tool::text && now_.marks.size() < kMaxMarks) {
        draft_ = Mark{ .tool = tool, .points = std::vector(tool == Tool::pen ? 1 : 2, p), .style = style() };
        grip_  = Grip::draw;
    }
}

void Drawing::drag(Point p) {
    if (grip_ == Grip::none) return;
    if (grip_ == Grip::draw) {
        if (draft_->tool != Tool::pen) draft_->points.back() = p;
        else if (draft_->points.size() < kMaxPoints && distance(p, draft_->points.back()) >= 1.5f) draft_->points.push_back(p);
        return;
    }
    if (!saved_ && grip_ == Grip::move && distance(p, start_) <= 1) return;
    if (!std::exchange(saved_, true)) save();
    if (grip_ == Grip::crop) return void(now_.crop = drag_crop(start_rect_, start_, p, handle_, size));

    Mark m = *start_mark_;
    if (grip_ == Grip::move) {
        for (Point & q : m.points) q = q + (p - start_);
    } else if (m.tool == Tool::line || m.tool == Tool::arrow) {
        (handle_ == 0 ? m.points.front() : m.points.back()) = p;
    } else {
        Point a{ start_rect_.x, start_rect_.y }, b{ start_rect_.right(), start_rect_.bottom() };
        (handle_ == 0 || handle_ == 3 ? a.x : b.x) = p.x;
        (handle_ <= 1 ? a.y : b.y)                 = p.y;
        const Rect r = between(a, b);
        m.points     = { { r.x, r.y }, { r.right(), r.bottom() } };
    }
    replace(now_.selected, std::move(m));
}

int Drawing::release() {
    // A press without a movement draws only with the pen.
    const bool drawn = std::exchange(grip_, Grip::none) == Grip::draw && (draft_->tool == Tool::pen || distance(draft_->points.front(), draft_->points.back()) >= 4 * scale);
    if (drawn) add(std::move(*draft_));
    draft_.reset();
    return drawn ? static_cast<int>(now_.marks.size()) - 1 : -1;
}

}  // namespace cex::shot
