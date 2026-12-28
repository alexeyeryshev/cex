#include "../base/files.hpp"
#include "../system/apps.hpp"
#include "../ui/glass.hpp"
#include "island.hpp"

// The two sheets of the island: the list "Send to", and the editor of the rule "Always…".

namespace cex::annotate {

using namespace ui;
using namespace ui::glass;
using hud::clamp01;

namespace {

constexpr int   kMostRows = 7;
constexpr float kField = 32, kLine = 36, kTitle = 26, kEdge = 19, kOption = 44, kSpace = 2;  // `kEdge`: where the text starts.
constexpr Color kCoral = rgb(0xff7a6e);

std::string_view symbol_of(router::Scope s) { return s == router::Scope::site ? "globe" : s == router::Scope::folder ? "folder" : "macwindow"; }

Image icon_of(const router::ScopeOption & o) {
    if (o.scope != router::Scope::app) return {};
    if (!o.bundle_id.empty()) return Image::app_icon(o.bundle_id, 40);
    const auto apps = running_apps();
    const auto app  = std::ranges::find(apps, o.label, &AppInfo::name);
    return app != apps.end() ? Image::app_icon(app->bundle_id, 40) : Image();
}

}  // namespace

float Island::sheet_height(const State & s) const {
    const auto group = [](size_t n) { return kTitle + static_cast<float>(n) * (kOption + kSpace) - kSpace; };
    if (s.show != Show::saved) return s.rule ? 3 + group(s.rule->scopes.size()) + 6 + group(s.rule->targets.size()) + 8 + kPillHeight : 0;
    const auto rows  = found(s);
    const int  shown = std::min(static_cast<int>(rows.size()) - top_, kMostRows);
    const bool both  = shown > 1 && rows[static_cast<size_t>(top_)]->id == s.suggested;
    return kField + 4 + (shown > 0 ? (both ? 2 : 1) * kTitle + static_cast<float>(shown) * kLine : kLine) + (s.place ? 13 + kLine : 0) + kPopPad;
}

// Each word of the search is in the title, the folder, the id, or the reason.
std::vector<const router::Session *> Island::found(const State & s) const {
    std::vector<const router::Session *> out;
    const std::string                    query = lower(query_);
    const auto                           words = split_words(query);
    for (const router::Session & x : s.sessions) {
        const std::string all = words.empty() ? "" : lower(std::format("{}\n{}\n{}\n{}", x.title, x.directory, x.id, x.id == s.suggested ? s.reason : ""));
        if (std::ranges::all_of(words, [&](std::string_view w) { return all.contains(w); })) out.push_back(&x);
    }
    return out;
}

void Island::draw_list(Ui & ui, const State & s, Rect sheet) {
    Canvas &   c = ui.canvas();
    const Rect box{ sheet.x + kPopPad, sheet.y, sheet.w - 2 * kPopPad, kField };
    c.fill(box, gray(0, 0.26f), kField / 2);
    glass::symbol(c, Point{ sheet.x + 25, box.center().y }, "magnifyingglass", 12, gray(255, kInk2));
    if (query_.empty()) c.text({ sheet.x + 44.5f, box.y, 200, box.h }, "Search sessions…", kLead, gray(255, 0.58f));
    Theme look      = ui.theme();
    look.accent_ink = gray(255, 0.92f);  // The caret.
    const auto        themed = ui.themed(look);
    const FieldResult field  = ui.text_field({ sheet.x + 41, box.y, sheet.w - 63, box.h }, query_,
                                             { .font = kBody, .boxed = false, .focus = open_, .label = "Search sessions…", .max_bytes = 120, .color = gray(255, kInk) });
    if (field.changed) selected_ = top_ = 0;

    const auto rows  = found(s);
    const int  n     = static_cast<int>(rows.size());
    const auto send_to = [&](int row) { then_ = [this, to = *rows[static_cast<size_t>(row)], always = always_ || (ui.event().mods & mod::shift)] { send(to, always); }; };
    const auto move    = [&](int by) {
        if (n) selected_ = (selected_ + by + n) % n, top_ = std::clamp(top_, std::max(selected_ - kMostRows + 1, 0), selected_);
    };
    if (ui.key(key::down)) move(1);
    if (ui.key(key::up)) move(-1);
    if (field.submitted && n) send_to(selected_);
    if (field.cancelled) open(false);
    if (ui.event().kind == ui::Event::Kind::scroll && ui.hovers(sheet)) {
        wheel_ -= ui.event().scroll.y;
        const int by = static_cast<int>(wheel_ / kLine);
        wheel_ -= static_cast<float>(by) * kLine, top_ = std::clamp(top_ + by, 0, std::max(n - kMostRows, 0));
        ui.take_event();
    }

    const float foot = sheet.bottom() - kPopPad - (s.place ? kLine : 0);
    float       y    = box.bottom() + 4;
    const auto  take = [&](float h) { return Rect{ box.x, std::exchange(y, y + h), box.w, h }; };
    {
        const auto       in = c.clip({ sheet.x, y, sheet.w, std::max(foot - (s.place ? 7 : 0) - y, 0.f) });  // While the sheet grows, it covers the rows at its end.
        std::string_view section;
        if (!n) c.text(take(kLine).inset(kEdge - kPopPad, 0), "No sessions match", kLead, gray(255, 0.58f));
        for (int i = top_; i < std::min(n, top_ + kMostRows); ++i) {
            const router::Session & x         = *rows[static_cast<size_t>(i)];
            const auto              own       = ui.scope(x.id);
            const bool              suggested = x.id == s.suggested, on = i == selected_, always = on && always_;
            if (const std::string_view head = suggested ? "Suggested" : "Recent"; head != section)
                c.text(take(kTitle).inset(kEdge - kPopPad, 0).moved(0, 1.5f), section = head, kHead, gray(255, 0.62f));
            const Rect    r = take(kLine);
            const Control b = control(ui, r, x.name(), { .on = on, .radius = 16 });
            if (b.touch.hover && ui.event().kind == ui::Event::Kind::move) selected_ = i;
            if (b.clicked) send_to(i);

            float right = r.right() - 13;
            if (on) {
                const float half = always ? 16.5f : 10;
                const Point p{ r.right() - 8 - half, r.center().y };
                const Color ink = always ? kGreen : gray(255, 0.80f);
                c.fill({ p.x - half, p.y - 10, 2 * half, 20 }, always ? fade(kGreen, 0.24f) : gray(255, 0.14f), 8);
                glass::symbol(c, Point{ p.x + (always ? 6.5f : 0), p.y }, "return", 9, ink);
                if (always) glass::symbol(c, Point{ p.x - 6.5f, p.y }, "shift", 9, ink);
                right = p.x - half - 9;
            }
            const std::string about = always ? "Always" : suggested && !s.reason.empty() ? s.reason : file_name(trim(x.directory));
            const float       left = sheet.x + kEdge, span = right - left, side = std::min({ width(about, kSmall), std::max(0.32f * span, span - width(x.name()) - 14), 0.45f * span });
            c.text({ right - side, r.y, side, r.h }, about, kSmall, always ? kGreen : gray(255, on ? 0.66f : 0.52f), Align::right);
            c.text({ left, r.y, span - (side > 0 ? side + 14 : 0), r.h }, x.name(), on ? kBody : kLead, gray(255, on ? 1 : 0.88f));
        }
    }
    if (n > kMostRows) {
        const float from = box.bottom() + 4 + kTitle + 2, to = std::min(y, foot) - (s.place ? 2 : 14), all = to - from, h = std::max(all * kMostRows / static_cast<float>(n), 20.f);
        c.fill({ sheet.right() - 4.5f, from + (all - h) * ui.animate(static_cast<float>(top_) / static_cast<float>(n - kMostRows)), 2.5f, h }, gray(255, 0.24f), 1.25f);
    }
    if (!s.place) return;

    const Rect  r{ box.x, foot, box.w, kLine };
    const Touch t  = ui.touch(r, { .label = "Always send", .value = always_ ? "1" : "0", .role = "switch", .cursor = Cursor::hand });
    const float on = clamp01(ui.animate(always_, 30));
    c.hairline(sheet.x + kEdge, foot - 6.25f, sheet.w - 2 * kEdge, gray(255, kHair));
    glass::symbol(c, Point{ sheet.x + 25, r.center().y }, symbol_of(s.place->scope), 12, mix(gray(255, 0.62f), fade(kGreen, kInk), on));
    const std::string label = always_ && n ? std::format("Always send {} → {}", s.place->label, rows[static_cast<size_t>(selected_)]->name()) : "Always send from " + s.place->label;
    const Rect        flip  = r.at_right({ 34, 20 }, 8), text{ sheet.x + 38, r.y, flip.x - 12 - sheet.x - 38, r.h };
    c.text(text, label, width(label, kLead) > text.w ? kSmall : kLead, gray(255, 0.74f + 0.22f * on));
    green_switch(ui, flip, always_);
    if (t.clicked) always_ = !always_;
}

void Island::draw_editor(Ui & ui, const State & s, Rect sheet) {
    Canvas &     c    = ui.canvas();
    const Rule & rule = *s.rule;
    if (icons_.empty()) icons_ = rule.scopes | std::views::transform(icon_of) | std::ranges::to<std::vector>();
    const auto line = [&](float at) { c.fill({ sheet.x, at, sheet.w, 0.5f }, gray(255, kHair)); };
    float      y    = sheet.y + 3;
    const auto head = [&](std::string_view text) { c.text({ sheet.x + kEdge, std::exchange(y, y + kTitle) + 2, 200, kTitle }, text, kHead, gray(255, 0.60f)); };
    const auto row  = [&](bool on, std::string_view label, std::string_view detail, const Image & picture, std::string_view symbol) {
        const Rect    r = Rect{ sheet.x + kPopPad, std::exchange(y, y + kOption + kSpace), sheet.w - 2 * kPopPad, kOption };
        const Control b = control(ui, r, label, { .on = on, .radius = 16 });
        const float   lit = clamp01(ui.animate(on, 30)), left = sheet.x + 49, wide = r.right() - (on ? 32 : 13) - left;
        c.border(r, { gray(255, 0.09f * lit), 0.5f }, 16);
        if (const Rect at{ sheet.x + kEdge, r.center().y - 10, 20, 20 }; picture) {
            c.box(at.inset(1.75f), gray(255, 0.06f), { gray(255, 0.16f), 0.5f }, 4);
            c.image(at, picture);
        } else {
            glass::symbol(c, at.center(), symbol, symbol == "globe" ? 15 : 14, gray(255, std::lerp(0.64f, 0.94f, lit)));
        }
        c.text({ left, r.y - (detail.empty() ? 0 : 7.5f), wide, r.h }, label, kBody, gray(255, std::lerp(0.90f, 1.f, lit)));
        c.text({ left, r.y + 8, wide, r.h }, detail, kSmall, gray(255, std::lerp(0.54f, 0.68f, lit)));
        if (on) glass::symbol(c, Point{ r.right() - 18, r.center().y }, "checkmark", 11.5f, gray(255, kInk), Weight::semibold);
        return b.clicked;
    };
    const Rect foot{ sheet.x, sheet.bottom() - kPillHeight, sheet.w, kPillHeight };
    {
        const auto in = c.clip({ sheet.x, sheet.y, sheet.w, std::max(foot.y - sheet.y, 0.f) });
        line(sheet.y);
        head("When I annotate");
        for (size_t i = 0; i < rule.scopes.size(); ++i)
            if (const auto & o = rule.scopes[i]; row(i == scope_, o.label, o.detail, icons_[i], symbol_of(o.scope))) scope_ = i;
        y += 6 - kSpace;
        head("Send to");
        for (size_t i = 0; i < rule.targets.size(); ++i)
            if (const auto & o = rule.targets[i]; row(i == target_, o.label, o.detail, {}, o.folder ? "folder" : "bubble.left")) target_ = i;
    }

    line(foot.y);
    Rect                   in     = foot.inset(kPopPad);
    const bool             other  = scope_ != rule.scope || target_ != rule.target;
    const std::string_view yes    = !rule.saved ? "Save rule" : other ? "Update rule" : "Done", no = rule.saved ? "Remove rule" : "Cancel";
    const Control          commit = control(ui, in.cut_right(width(yes) + 28), yes, { .fill = Fill::solid });
    const Control          leave  = control(ui, in.cut_left(width(no) + 26), no, { .low = true, .bare = rule.saved });
    if (rule.saved) c.fill(leave.rect, fade(kRed, leave.touch.press ? 0.24f : leave.touch.hover ? 0.14f : 0), kButton / 2);
    c.text(commit.rect, yes, kBody, commit.ink, Align::center);
    c.text(leave.rect, no, kBody, rule.saved ? fade(kCoral, leave.touch.hover ? 1 : 0.90f) : leave.ink, Align::center);

    const size_t n = rule.scopes.size();
    if (ui.key(key::down) && n) scope_ = (scope_ + 1) % n;
    if (ui.key(key::up) && n) scope_ = (scope_ + n - 1) % n;
    if (commit.clicked || ui.key(key::enter)) {
        if (!rule.saved || other) then_ = [this, a = scope_, b = target_] { remember(a, b); };
        open(false);
    } else if (leave.clicked || ui.key(key::escape)) {
        if (rule.saved && leave.clicked) then_ = [this] { forget(); };
        open(false);
    }
}

}  // namespace cex::annotate
