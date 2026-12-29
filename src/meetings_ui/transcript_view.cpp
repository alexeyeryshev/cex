#include "transcript_view.hpp"

#include "parts.hpp"

namespace cex {
using namespace ui;

namespace {

constexpr Font  kText{ .size = 14 }, kName{ .size = size::sub, .weight = Weight::medium };
constexpr float kLine = 20.5f, kLetter = 6.9f;  // The height of a line, and the usual width of a letter.
constexpr float kPause = 22, kHead = 19, kGap = 16;
constexpr float kTime = 68;                     // The width of the time.
constexpr float kNear = 300;                    // So far from the view, a turn gets its real height before it shows.

float guess(std::string_view text, float width) { return kLine * std::ceil(static_cast<float>(count_chars(text)) * kLetter / std::max(width, 1.f)); }

}  // namespace

float TranscriptView::Row::height() const { return (turn.pause_ms ? kPause : 0) + kHead + text_height + kGap; }

void TranscriptView::set(std::vector<MeetingTurn> turns) {
    // A running meeting gets new turns at its end. The others keep their layout.
    std::vector<Row> rows(turns.size());
    for (size_t i = 0; i < rows.size(); ++i) {
        if (i < rows_.size() && rows_[i].turn.text == turns[i].text) rows[i] = std::move(rows_[i]);
        else rows[i].text_height = guess(turns[i].text, width_);
        rows[i].turn = std::move(turns[i]);
    }
    rows_    = std::move(rows);
    edit_.at = -1;
}

float TranscriptView::draw(Ui & ui, Rect area, Rect view, bool editable) {
    // The first turn in the view keeps its place.
    size_t first  = 0;
    float  anchor = area.y;
    while (first < rows_.size() && anchor + rows_[first].height() <= view.y) anchor += rows_[first++].height();

    const Color ink   = ui.theme().text;
    const float width = std::floor(area.w * kTextPart);
    const bool  other = std::exchange(width_, width) != width;
    if (std::exchange(ink_, ink) != ink || other)
        for (Row & r : rows_) {
            r.text.reset();
            if (other) r.text_height = guess(r.turn.text, width);
        }
    const auto measure = [&](Row & r) {
        if (!r.text) r.text.emplace(r.turn.text, kText, ink, width, kLine), r.text_height = r.text->size().h;
        return r.height();
    };
    size_t begin = first, end = first;
    for (float y = anchor; end < rows_.size() && y < view.bottom() + kNear; ++end) y += measure(rows_[end]);
    for (float y = anchor; begin > 0 && y > view.y - kNear;) y -= measure(rows_[--begin]);

    float y = area.y;
    for (size_t i = 0; i < rows_.size(); ++i) {
        Row &      r = rows_[i];
        const Rect all{ area.x, y, area.w, r.height() };
        if (i < begin || i >= end) r.text.reset();
        else if (all.touches(view)) draw(ui, r, all, editable);
        y += all.h;
        if (i + 1 == first) shift_ += y - anchor;
    }
    return y - area.y;
}
void TranscriptView::hold(ScrollState & scroll) {
    const float by = std::exchange(shift_, 0.f);
    scroll.offset += by;
    if (scroll.target) *scroll.target += by;
}

void TranscriptView::draw(Ui & ui, Row & row, Rect r, bool editable) {
    const Theme &       t    = ui.theme();
    Canvas &            c    = ui.canvas();
    const MeetingTurn & turn = row.turn;
    const auto          s    = ui.scope(static_cast<uint64_t>(turn.start_ms) * 2 + std::to_underlying(turn.track));
    if (turn.pause_ms) c.text({ r.x, r.y, r.w, 16 }, length_label(turn.pause_ms) + " pause", { .size = size::caption }, t.text3), r.cut_top(kPause);
    r.h -= kGap;

    const bool hot = editable && ui.hovers(r);
    if (ui.handling() && std::exchange(row.hot, hot) != hot) ui.redraw(r.inset(0, -4));
    if (hot && ghost_button(ui, { r.right() - size::icon_hit, r.y - 3, size::icon_hit, 22 }, "trash", "Delete", t.text3)) return remove(turn);

    const bool can_name = editable && !turn.speaker.empty();
    if (can_name && edit_.at == turn.start_ms) {
        const Rect        box{ r.x, r.y - 4, std::min(r.w - 2 * size::icon_hit, 220.f), 21 };
        const FieldResult f    = ui.text_field(box, edit_.name, { .placeholder = "Speaker name", .font = { .size = size::sub }, .focus = true, .max_bytes = 200 });
        const auto        kind = ui.event().kind;
        const bool        left = ui.handling() && (kind == Event::Kind::scroll || (kind == Event::Kind::down && !ui.hovers(box)));
        if (f.submitted) name(turn, edit_.name);
        if (f.submitted || f.cancelled || left) edit_.at = -1, ui.focus_none();
    } else {
        const Rect  who{ r.x, r.y, std::min(text_width(turn.label, kName) + 1, r.w - kTime - 8.5f - size::icon_hit), 16 };
        const Touch on = can_name ? ui.touch(who, { .label = turn.label, .tooltip = "Rename Speaker" }) : Touch{};
        c.text(who, turn.label, kName, on.hover ? t.text : t.text2);
        c.text({ who.right() + 8.5f, r.y + 0.5f, kTime, 15 }, meeting_time(turn.start_ms), { .size = size::micro, .digits = true }, t.text3);
        if (on.clicked) edit_ = { turn.start_ms, turn.label };
    }
    c.text({ r.x, r.y + kHead }, *row.text);
    ui.touch({ r.x, r.y + kHead, r.w, row.text_height }, { .label = turn.text, .role = "text", .enabled = false });  // Only for VoiceOver.
}

}  // namespace cex
