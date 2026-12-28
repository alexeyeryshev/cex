#include "card.hpp"

#include "../base/text.hpp"
#include "../ui/glass.hpp"

#include <CoreGraphics/CoreGraphics.h>
#include <cmath>
#include <ranges>

namespace cex {
namespace {

using namespace ui;
using Kind = PickItem::Kind;

// Each corner has the radius of the corner around it minus the space between them.
constexpr float kInset = 6, kPad = 16, kSmall = 8, kEdge = 8;                // Around the parts; around text; around buttons; where content fades out.
constexpr float kRadius = 22, kPart = kRadius - kInset, kButton = kPart - kSmall;
constexpr float kTop = 48, kListWidth = 300, kHints = 32, kRowHeight = 72, kRowGap = 2, kDay = 28, kLine = 18, kDigit = 18, kTextX = 44, kButtonHeight = 28;
constexpr float kPicture = 220;
constexpr Size  kThumb{ 44, 32 };

constexpr Color lit(float strength) { return rgb(0xf2f7ff, strength); }
constexpr Color kText = rgb(0xfafafa), kText2 = rgb(0xc8cad2), kText3 = rgb(0xabaeb8), kAccent = rgb(0x6e8bff), kGreen = rgb(0x4ade80);
constexpr Color kField = lit(0.08f), kPane = lit(0.055f), kWell = lit(0.06f), kSelected = lit(0.14f), kHover = lit(0.07f), kPress = lit(0.18f), kHair = lit(0.10f);
constexpr Font  kHead{ .size = 11, .weight = Weight::semibold }, kMeta{ .size = 11, .digits = true }, kKeys{ .size = 11, .weight = Weight::medium, .digits = true };

constexpr KeyCode kKeyO = 31, kKeypadEnter = 76;
constexpr int     kThumbPixels = 128, kPicturePixels = 800;

struct Look {
    std::string_view symbol;
    Color            fill, ink;  // Of the badge.
};
constexpr Look kPictureLook{ "photo", rgb(0x5b7cff, 0.24f), rgb(0xb4c3ff) };
constexpr Look kLooks[] = { { "", kWell, kText2 }, kPictureLook, { "film", rgb(0xf2b93c, 0.20f), rgb(0xf7d88c) }, { "waveform", kWell, kText2 }, kPictureLook };  // In the order of `Kind`.
constexpr const Look & look(Kind k) { return kLooks[static_cast<size_t>(k)]; }

std::string joined(std::vector<std::string_view> parts) {
    std::erase(parts, "");
    return join(parts, " · ");
}

enum class Fill : uint8_t { quiet, lit, soft, solid };  // Nothing until the pointer comes; the selected one of several; a button; the main button.
struct Pill {
    Fill             fill   = Fill::soft;
    std::string_view hint   = {};  // The key, after the label.
    float            radius = kButton, size = 12;
    Color            ink    = kText;
};
float pill_width(std::string_view label, const Pill & p) {
    const float hint = p.hint.empty() ? 0 : 6 + std::ceil(text_width(p.hint, { .size = p.size - 0.5f }));
    return std::ceil(text_width(label, { .size = p.size, .weight = Weight::medium })) + 20 + hint;
}
bool pill(Ui & ui, Rect r, std::string_view label, const Pill & p, Here here = {}) {
    const Touch t    = ui.touch(r, { .label = label, .value = p.fill == Fill::lit ? "1" : "" }, here);
    Color       fill = kClear, ink = p.ink;
    switch (p.fill) {
        case Fill::quiet: fill = t.press ? kPress : t.hover ? kHover : kClear, ink = t.hover ? kText : kText2; break;
        case Fill::lit: fill = lit(0.16f); break;
        case Fill::soft: fill = t.press ? kPress : lit(t.hover ? 0.16f : 0.10f); break;
        case Fill::solid: fill = rgb(0xf2f2f2, t.press ? 0.78f : t.hover ? 0.90f : 1), ink = rgb(0x161616); break;
    }
    Canvas & c = ui.canvas();
    c.fill(r, fill, p.radius);
    const Font  font{ .size = p.size, .weight = Weight::medium };
    const float width = pill_width(label, p) - 20;
    Rect        in    = r.centered({ width, r.h });
    c.text(in.cut_left(std::ceil(text_width(label, font))), label, font, ink);
    in.cut_left(6);
    c.text(in, p.hint, { .size = p.size - 0.5f }, fade(ink, p.fill == Fill::solid ? 0.60f : 0.55f));
    return t.clicked;
}

// Draws the body, which fades out at the top and at the bottom of the area. The glass has no solid color that could cover it.
void fading(Canvas & c, Rect r, float top, float bottom, const Fn<void()> & body) {
    CGContext * const cg = c.cg();
    if (!cg) return body();
    CGContextSaveGState(cg);
    CGContextClipToRect(cg, CGRectMake(r.x, r.y, r.w, r.h));
    CGContextBeginTransparencyLayer(cg, nullptr);
    body();
    CGContextSetBlendMode(cg, kCGBlendModeDestinationOut);
    c.fill(Rect{ r.x, r.y, r.w, top }, Gradient{ kBlack, kClear });
    c.fill(Rect{ r.x, r.bottom() - bottom, r.w, bottom }, Gradient{ kClear, kBlack });
    CGContextEndTransparencyLayer(cg);
    CGContextRestoreGState(cg);
}

}  // namespace

Theme PasteCard::theme() {
    Theme t = make_theme(true, false);
    t.text = kText, t.text2 = kText2, t.text3 = kText3, t.accent = t.accent_ink = kAccent;
    return t;
}

// --- Actions ----------------------------------------------------------------------------------------------------

void PasteCard::run(Action a) {
    if (a == Action::close) return act(a, {});
    if (!list.row() || (a == Action::open && list.row()->item.kind == Kind::dictation)) return;
    PickItem item = list.row()->item;
    item.text     = text();
    if (a == Action::copy) copied_ = true, copied_end_ = Timer::once(1100ms, [this] { copied_ = false, changed(); });
    act(a, std::move(item));
}
void PasteCard::select(size_t i) {
    if (i >= list.shown.size() || i == list.selected) return;
    list.selected = i;
    reveal_       = Reveal::row;
}
void PasteCard::move(int by) { select(static_cast<size_t>(std::clamp(static_cast<int>(list.selected) + by, 0, std::max(static_cast<int>(list.shown.size()) - 1, 0)))); }
void PasteCard::filter(PickScope scope, std::string query, bool keep_selection) {
    list.scope = scope, list.query = std::move(query);
    list.filter(keep_selection);
    reveal_ = Reveal::top;
}

void PasteCard::keys(Ui & ui) {
    const Event & e = ui.event();
    // The user can still hold the shortcut that opened the picker.
    if (e.kind != Event::Kind::key || (e.mods & (mod::opt | mod::ctrl))) return;
    if (ui.key(key::escape)) {
        if (list.query.empty()) return run(Action::close);
        ui.focus_none();
        return filter(list.scope, {});
    }
    if (e.key == key::enter || e.key == kKeypadEnter) return ui.take_event(), run(Action::paste);  // Also with ⌘ or ⇧.
    if (ui.command(key::c)) return run(Action::copy);
    if (ui.command(kKeyO)) return run(Action::open);
    if (has_raw() && ui.key(key::tab)) return void(raw_ = !raw_);
    constexpr std::pair<KeyCode, int> kSteps[] = { { key::up, -1 }, { key::down, 1 }, { key::page_up, -5 }, { key::page_down, 5 } };
    for (const auto & [code, by] : kSteps)
        if (ui.key(code)) return move(by);
    if (ui.editing()) return;

    if (ui.key(key::home)) return select(0);
    if (ui.key(key::end)) return select(list.shown.size() - 1);
    const auto scopes = list.scopes();
    const auto scope  = std::ranges::find(scopes, list.scope);
    if (ui.key(key::left)) return scope != scopes.begin() ? filter(scope[-1], list.query) : void();
    if (ui.key(key::right)) return scope + 1 != scopes.end() ? filter(scope[1], list.query) : void();
    if (!list.query.empty() && ui.key(key::backspace)) return focus_ = true, filter(list.scope, std::string(cut(list.query, list.query.size() - 1)));
    const std::string typed = ui.typed();
    if (typed.empty()) return;
    if (typed == "j" || typed == "k") return move(typed == "j" ? 1 : -1);
    if (list.query.empty() && typed.size() == 1 && typed[0] >= '1' && typed[0] <= '9') {
        const auto i = static_cast<size_t>(typed[0] - '1');
        return i < list.shown.size() ? select(i), run(Action::paste) : void();
    }
    focus_ = true;
    if (typed != "/" && typed != " ") filter(list.scope, list.query + typed);
}

// --- Previews ---------------------------------------------------------------------------------------------------

const Preview & PasteCard::preview(const PickRow & row, int side) {
    const auto [it, is_new] = previews_.try_emplace(Key{ &row, side });
    if (is_new && !row.item.picture().empty()) {
        it->second.loading = true;
        waiting_.push_back(it->first);
        if (!std::exchange(loading_, true)) start(load());
    }
    return it->second;
}
// One after the other, because the decoder needs up to 128 MB for a large picture.
Task<> PasteCard::load() {
    const auto keep = alive_.weak();
    co_await sleep(0ms);  // The first frame is more important.
    while (!keep.expired() && !waiting_.empty()) {
        const Key key = waiting_.back();
        waiting_.pop_back();
        Preview p = co_await load_preview(key.first->item.picture(), key.second);
        if (keep.expired()) co_return;
        previews_[key] = std::move(p);
        changed();
    }
    if (!keep.expired()) loading_ = false;
}

// --- Drawing ----------------------------------------------------------------------------------------------------

void PasteCard::draw(Ui & ui, Rect card) {
    if (ui.event().kind == Event::Kind::down && !card.contains(ui.pointer())) return run(Action::close);
    // Small text needs dark glass, also over a white window. In a picture, the result is 0x19191c.
    ui.glass(card, { .radius = kRadius, .tint = fade(glass::kSmoke, 0.66f), .enter = 0.95f, .flat = rgb(0x1e1e20) }, [&] {
        keys(ui);
        ui.canvas().fill(card, fade(glass::kSmoke, 0.26f), kRadius);
        Rect body = card;
        draw_search(ui, body.cut_top(kTop).inset(kInset));
        if (list.shown.empty()) {
            Canvas &    c = ui.canvas();
            const float y = body.y + (body.h - kHints) / 2;
            c.symbol({ body.x, y - 48, body.w, 32 }, "magnifyingglass", 26, kText3);
            c.text({ body.x, y - 4, body.w, 20 }, list.all.empty() ? "Nothing here yet" : "No matches", { .size = 15, .weight = Weight::medium }, kText, Align::center);
            if (!list.all.empty()) c.text({ body.x, y + 18, body.w, 16 }, list.query.empty() ? "Switch filter to see all items" : "Press Esc to clear filter", { .size = 12 }, kText3, Align::center);
            return draw_hints(ui, body.cut_bottom(kHints));
        }
        Rect left = body.cut_left(kListWidth);
        draw_hints(ui, left.cut_bottom(kHints));
        draw_list(ui, left);
        draw_item(ui, { body.x, body.y, body.w - kInset, body.h - kInset });
    });
}

void PasteCard::draw_search(Ui & ui, Rect r) {
    Canvas & c = ui.canvas();
    c.fill(r, kField, kPart);
    c.symbol({ r.x + 10, r.y, kDigit, r.h }, "magnifyingglass", 14, kText2, Weight::medium);

    Rect in = r.inset(5);
    in.x    = r.x - kInset + kTextX;
    in.w    = r.right() - 5 - in.x;
    for (const PickScope s : list.scopes() | std::views::reverse) {
        const Pill look{ .fill = s == list.scope ? Fill::lit : Fill::quiet, .radius = kPart - 5 };
        const auto name = name_of(s);
        if (pill(ui, in.cut_right(pill_width(name, look)), name, look) && s != list.scope) filter(s, list.query);
        in.cut_right(2);
    }
    in.cut_right(10);
    constexpr Font    kCount{ .size = 11.5f, .digits = true };
    const std::string count = list.count();
    c.text(in.cut_right(std::ceil(text_width(count, kCount))), count, kCount, kText3);
    in.cut_right(8);
    if (!list.query.empty()) {
        const Rect  button = in.cut_right(24).at_right({ 20, 20 }, 2);
        const Touch t      = ui.touch(button, { .label = "Clear filter" });
        c.symbol(button, "xmark.circle.fill", 13, kText2);
        if (t.clicked) ui.focus_none(), filter(list.scope, {});
    }
    std::string       query = list.query;
    const FieldResult field = ui.text_field(in, query, { .placeholder = "Type to filter", .font = { .size = 15 }, .boxed = false, .focus = focus_, .select = false, .max_bytes = 512 });
    if (field.focused) focus_ = false;
    if (field.changed) filter(list.scope, std::move(query), true);
    // The symbol and the space around the text also start a search.
    if (ui.touch({ r.x, r.y, in.right() - r.x, r.h }, { .cursor = Cursor::text }).press) focus_ = !ui.editing();
}

void PasteCard::draw_list(Ui & ui, Rect r) {
    struct Header {
        float            y;
        std::string_view name;
    };
    std::vector<Header> days;
    std::vector<float>  rows;
    float               height = 0;
    for (const PickRow * row : list.shown) {
        if (days.empty() || days.back().name != row->day) days.push_back({ height, row->day }), height += kDay;
        rows.push_back(height);
        height += kRowHeight + kRowGap;
    }
    const auto header = [&](float y, std::string_view name) { ui.canvas().text({ r.x + kPad, y, r.w - 2 * kPad, kDay }, name, kHead, kText3); };

    ScrollState & scroll = ui.scroll_area(r, [&](Rect content) {
        // The header of the first visible day stays at the top, until the next one pushes it out. The rows disappear below it.
        const float offset = r.y - content.y;
        const auto  next   = std::ranges::find_if(days, [&](const Header & d) { return d.y > offset + 0.5f; });
        const auto  now    = next - 1;
        const float push   = next == days.end() ? 0 : std::min(next->y - offset - kDay, 0.f), covered = offset > 0 ? kDay + push : 0;
        ui.clip({ r.x, r.y, r.w, kDay + push }, [&] { header(r.y + push, now->name); });
        const Rect below{ r.x, r.y + covered, r.w, r.h - covered };
        ui.clip(below, [&] {
            fading(ui.canvas(), below, std::clamp(offset - now->y, 0.f, kEdge), kEdge, [&] {
                for (auto d = days.begin(); d != days.end(); ++d)
                    if (d != now) header(content.y + d->y, d->name);
                for (size_t i = 0; i < rows.size(); ++i) draw_row(ui, { r.x + kInset, content.y + rows[i], r.w - 2 * kInset, kRowHeight }, i);
            });
        });
        return height + kEdge;
    });
    const Reveal reveal = std::exchange(reveal_, Reveal::none);
    if (const float top = rows[list.selected]; reveal == Reveal::top && list.selected < 5) scroll.target = 0;
    else if (reveal != Reveal::none) scroll.reveal(top - kDay, top + kRowHeight, kEdge);
}

void PasteCard::draw_row(Ui & ui, Rect r, size_t i) {
    const PickRow & row = *list.shown[i];
    const bool      on = i == list.selected, media = row.item.kind != Kind::dictation;
    const auto      s = ui.scope(reinterpret_cast<uintptr_t>(&row));
    const Touch     t = ui.touch(r, { .label = row.title, .value = on ? "1" : "", .role = "row" });
    if (t.clicked || (ui.event().kind == Event::Kind::down && t.press)) ui.focus_none(), select(i);
    if (t.double_clicked) run(Action::paste);
    Canvas & c = ui.canvas();
    if (!c.shows(r)) return;

    if (on || t.hover) c.fill(r, on ? kSelected : kHover, kPart);
    const float     x = r.x - kInset + kTextX, width = r.right() - (media ? kSmall + kThumb.w + 10 : 10) - x;
    const TextBlock title(row.title, { .size = 13 }, kText, width, kLine, 2);
    const float     y = r.y + (title.lines() > 1 ? 9 : 19), below = y + title.size().h + 2;
    if (list.query.empty() && i < 9) {
        const Rect digit{ r.x + 10, y, kDigit, kDigit };
        if (on) c.fill(digit, kHair, kPart - 10);
        c.text(digit, std::string(1, static_cast<char>('1' + i)), kKeys, on ? kText : kText3, Align::center);
    }
    c.text({ x, y + 1 }, title);
    const auto kind = media ? name_of(row.item.kind) : std::string_view();
    c.text({ x, below, width, 15 }, joined({ row.item.app.empty() ? kind : row.item.app, row.age }), kMeta, on ? kText2 : kText3);
    if (!media) return;

    const Rect thumb = r.at_right(kThumb, kSmall);
    // A frame of a video needs the video decoder, so the list shows it only after the user selected the row.
    const auto   large = previews_.find({ &row, kPicturePixels });
    const auto & image = row.item.kind != Kind::video ? preview(row, kThumbPixels).image : large != previews_.end() ? large->second.image : Image();
    c.fill(thumb, kWell, kButton);
    if (image) c.image(thumb, image, kButton, Fit::fill);
    else c.symbol(thumb, look(row.item.kind).symbol, 12, kText3);
}

void PasteCard::draw_item(Ui & ui, Rect r) {
    const PickItem & item = list.row()->item;
    const Look &     l    = look(item.kind);
    const auto       kind = name_of(item.kind);
    Canvas &         c    = ui.canvas();
    c.fill(r, kPane, kPart);

    constexpr Font kBadge{ .size = 11, .weight = Weight::medium };
    const float    badge_width = std::ceil(text_width(kind, kBadge)) + 16;
    const Rect     badge{ r.right() - kSmall - badge_width, r.y + kSmall, badge_width, 22 };
    c.fill(badge, l.fill, kButton);
    c.text(badge, kind, kBadge, l.ink, Align::center);
    c.text({ r.x + kPad, badge.y, badge.x - 8 - r.x - kPad, badge.h }, item.app.empty() ? kind : item.app, { .size = 14, .weight = Weight::semibold }, kText);

    std::string words, pixels;
    if (const uint32_t n = count_words(text())) words = n == 1 ? "1 word" : std::format("{} words", n);
    if (const auto p = previews_.find({ list.row(), kPicturePixels }); p != previews_.end() && p->second.pixels.w > 0) pixels = std::format("{}×{}", p->second.pixels.w, p->second.pixels.h);
    c.text({ r.x + kPad, r.y + 30, r.w - 2 * kPad, 16 }, joined({ list.row()->day, list.row()->age, words, pixels, item.facts }), { .size = 11.5f, .digits = true }, kText3);

    // The buttons, from the right.
    Rect       foot   = r.inset(kSmall);
    foot              = foot.cut_bottom(kButtonHeight);
    const auto button = [&](std::string_view label, const Pill & p) {
        const bool clicked = pill(ui, foot.cut_right(pill_width(label, p)), label, p);
        foot.cut_right(6);
        return clicked;
    };
    if (button("Paste", { .fill = Fill::solid, .hint = "↵" })) run(Action::paste);
    if (button(copied_ ? "Copied" : "Copy", { .hint = copied_ ? "" : "⌘C", .ink = copied_ ? kGreen : kText })) run(Action::copy);
    if (item.kind != Kind::dictation && button("Open", {})) run(Action::open);
    if (has_raw()) {
        const Pill  on{ .fill = Fill::lit, .radius = kButton - 2, .size = 11.5f }, off{ .fill = Fill::quiet, .radius = kButton - 2, .size = 11.5f };
        const float left = pill_width("Cleaned", on), right = pill_width("Raw", on);
        Rect        track = foot.cut_left(left + right + 6);
        c.fill(track, kWell, kButton);
        track = track.inset(2);
        if (pill(ui, track.cut_left(left), "Cleaned", raw_ ? off : on)) raw_ = false;
        if (pill(ui, track.cut_right(right), "Raw", raw_ ? on : off)) raw_ = true;
    }

    const Rect body{ r.x, r.y + 48, r.w, foot.y - kSmall - r.y - 48 };
    if (item.kind == Kind::dictation) draw_text(ui, body.inset(kPad, 0));
    else draw_picture(ui, { r.x + kSmall, body.y + kSmall, r.w - 2 * kSmall, kPicture }, foot.y - 10);
}

void PasteCard::draw_text(Ui & ui, Rect r) {
    const auto s = ui.scope(text());  // Another text starts at its top.
    ui.scroll_area(r, [&](Rect content) {
        if (!layout_ || layout_->first != text()) layout_.emplace(text(), TextBlock(text(), { .size = 14 }, kText, r.w, 21));
        fading(ui.canvas(), r, kEdge, kEdge, [&] { ui.canvas().text({ content.x, content.y + kEdge + 2 }, layout_->second); });
        return layout_->second.size().h + 2 * kEdge;
    });
}

void PasteCard::draw_picture(Ui & ui, Rect r, float bottom) {
    const PickItem & item = list.row()->item;
    const Preview &  p    = preview(*list.row(), kPicturePixels);
    Canvas &         c    = ui.canvas();
    if (p.image) {
        const Size  pixels = p.image.pixels();
        const float scale  = std::min(r.w / pixels.w, r.h / pixels.h);
        r.h                = std::round(pixels.h * scale);
        Rect        shown  = r.centered({ std::round(pixels.w * scale), r.h });
        shown.x            = std::round(shown.x);
        c.fill(r, kWell, kButton);
        ui.clip(r, [&] { c.image(shown, p.image, 0, Fit::stretch); }, kButton);
        c.border(r, { kHair, 0.5f }, kButton);
        if (item.kind == Kind::video) {
            const Rect play = r.centered({ 36, 36 });
            c.fill(play, gray(0, 0.55f), 18);
            c.symbol(play.moved(1, 0), "play.fill", 14, gray(255, 0.96f), Weight::semibold);
        }
    } else {
        c.fill(r, kWell, kButton);
        c.symbol({ r.x, r.center().y - 22, r.w, 26 }, look(item.kind).symbol, 22, kText3);
        c.text({ r.x, r.center().y + 6, r.w, 18 }, !p.loading ? "Preview unavailable" : item.kind == Kind::video ? "Loading video preview…" : "", { .size = 11.5f }, kText3, Align::center);
    }
    if (ui.touch(r, { .label = "Show in Finder" }).clicked) run(Action::open);

    const float y     = r.bottom() + 14;
    const int   lines = std::min(static_cast<int>((bottom - y) / 20), 3);
    if (lines < 1 || !c.shows({ r.x, y, r.w, 60 })) return;
    const bool said = !item.text.empty();
    c.text({ r.x + kPad - kSmall, y }, TextBlock(said ? item.text : list.row()->title, { .size = said ? 13.5f : 12 }, said ? kText : kText2, r.w - 2 * (kPad - kSmall), 20, lines));
}

void PasteCard::draw_hints(Ui & ui, Rect r) const {
    r.cut_left(kPad);
    const auto hint = [&](std::string_view keys, std::string_view what) {
        ui.canvas().text(r.cut_left(text_width(keys, kKeys) + 4), keys, kKeys, kText2);
        ui.canvas().text(r.cut_left(text_width(what, { .size = 11 }) + 14), what, { .size = 11 }, kText3);
    };
    const size_t digits = std::min<size_t>(list.shown.size(), 9);
    if (list.query.empty() && digits) hint(digits == 1 ? "1" : std::format("1–{}", digits), "Paste");
    if (has_raw()) hint("⇥", raw_ ? "Cleaned" : "Raw");
    if (!ui.editing()) hint("←→", "Filter");
    hint("esc", list.query.empty() ? "Close" : "Clear");
}

}  // namespace cex
