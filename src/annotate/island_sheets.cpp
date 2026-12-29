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

}  // namespace

std::vector<Image> Island::icons_of(std::span<const router::ScopeOption> scopes) {
    return scopes | std::views::transform([](const router::ScopeOption & o) {
               if (o.scope != router::Scope::app) return Image();
               if (!o.bundle_id.empty()) return Image::app_icon(o.bundle_id, 40);
               const auto apps = running_apps();
               const auto app  = std::ranges::find(apps, o.label, &AppInfo::name);
               return app != apps.end() ? Image::app_icon(app->bundle_id, 40) : Image();
           }) | std::ranges::to<std::vector>();
}

float Island::sheet_height(const Face & f) const {
    const State & s     = f.state;
    const auto    group = [](size_t n) { return kTitle + static_cast<float>(n) * (kOption + kSpace) - kSpace; };
    if (!can_open(s)) return 0;
    if (s.show != Show::saved) return 3 + group(s.rule->scopes.size()) + 6 + group(s.rule->targets.size()) + 8 + kPillHeight;
    const auto rows  = found(f);
    const int  shown = std::min(static_cast<int>(rows.size()) - f.sheet.top, kMostRows);
    const bool both  = shown > 1 && rows[static_cast<size_t>(f.sheet.top)]->id == s.suggested;
    return kField + 4 + (shown > 0 ? (both ? 2 : 1) * kTitle + static_cast<float>(shown) * kLine : kLine) + (s.place ? 13 + kLine : 0) + kPopPad;
}

// Each word of the search is in the title, the folder, the id, or the reason.
std::vector<const router::Session *> Island::found(const Face & f) {
    const State &                        s = f.state;
    std::vector<const router::Session *> out;
    const std::string                    query = lower(f.sheet.query);
    const auto                           words = split_words(query);
    for (const router::Session & x : s.sessions) {
        const std::string all = words.empty() ? "" : lower(std::format("{}\n{}\n{}\n{}", x.title, x.directory, x.id, x.id == s.suggested ? s.reason : ""));
        if (std::ranges::all_of(words, [&](std::string_view w) { return all.contains(w); })) out.push_back(&x);
    }
    return out;
}

void Island::draw_list(Ui & ui, Face & f, Rect sheet) {
    Canvas &      c = ui.canvas();
    const State & s = f.state;
    Sheet &       l = f.sheet;
    const Rect    box{ sheet.x + kPopPad, sheet.y, sheet.w - 2 * kPopPad, kField };
    c.fill(box, gray(0, 0.26f), kField / 2);
    glass::symbol(c, Point{ sheet.x + 25, box.center().y }, "magnifyingglass", 12, gray(255, kInk2));
    if (l.query.empty()) c.text({ sheet.x + 44.5f, box.y, 200, box.h }, "Search sessions…", kLead, gray(255, 0.58f));
    Theme look      = ui.theme();
    look.accent_ink = gray(255, 0.92f);  // The caret.
    const auto        themed = ui.themed(look);
    const FieldResult field  = ui.text_field({ sheet.x + 41, box.y, sheet.w - 63, box.h }, l.query,
                                             { .font = kBody, .boxed = false, .focus = l.open, .label = "Search sessions…", .max_bytes = 120, .color = gray(255, kInk) });
    if (field.changed) l.selected = l.top = 0;

    const auto rows  = found(f);
    const int  n     = static_cast<int>(rows.size());
    const auto send_to = [&](int row) { then_ = [this, to = *rows[static_cast<size_t>(row)], always = l.always || (ui.event().mods & mod::shift)] { send(to, always); }; };
    const auto move    = [&](int by) {
        if (n) l.selected = (l.selected + by + n) % n, l.top = std::clamp(l.top, std::max(l.selected - kMostRows + 1, 0), l.selected);
    };
    if (l.open && ui.key(key::down)) move(1);
    if (l.open && ui.key(key::up)) move(-1);
    if (field.submitted && n) send_to(l.selected);
    if (field.cancelled) open(false);
    if (ui.event().kind == ui::Event::Kind::scroll && ui.hovers(sheet)) {
        l.wheel -= ui.event().scroll.y;
        const int by = static_cast<int>(l.wheel / kLine);
        l.wheel -= static_cast<float>(by) * kLine, l.top = std::clamp(l.top + by, 0, std::max(n - kMostRows, 0));
        ui.take_event();
    }

    const float foot = sheet.bottom() - kPopPad - (s.place ? kLine : 0);
    float       y    = box.bottom() + 4;
    const auto  take = [&](float h) { return Rect{ box.x, std::exchange(y, y + h), box.w, h }; };
    {
        const auto       in = c.clip({ sheet.x, y, sheet.w, std::max(foot - (s.place ? 7 : 0) - y, 0.f) });  // While the sheet grows, it covers the rows at its end.
        std::string_view section;
        if (!n) c.text(take(kLine).inset(kEdge - kPopPad, 0), "No sessions match", kLead, gray(255, 0.58f));
        for (int i = l.top; i < std::min(n, l.top + kMostRows); ++i) {
            const router::Session & x         = *rows[static_cast<size_t>(i)];
            const auto              own       = ui.scope(x.id);
            const bool              suggested = x.id == s.suggested, on = i == l.selected, always = on && l.always;
            if (const std::string_view head = suggested ? "Suggested" : "Recent"; head != section)
                c.text(take(kTitle).inset(kEdge - kPopPad, 0).moved(0, 1.5f), section = head, kHead, gray(255, 0.62f));
            const Rect    r = take(kLine);
            const Control b = control(ui, r, x.name(), { .on = on, .radius = 16 });
            if (b.touch.hover && ui.event().kind == ui::Event::Kind::move) l.selected = i;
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
        c.fill({ sheet.right() - 4.5f, from + (all - h) * ui.animate(static_cast<float>(l.top) / static_cast<float>(n - kMostRows)), 2.5f, h }, gray(255, 0.24f), 1.25f);
    }
    if (!s.place) return;

    const Rect  r{ box.x, foot, box.w, kLine };
    const Touch t  = ui.touch(r, { .label = "Always send", .value = l.always ? "1" : "0", .role = "switch", .cursor = Cursor::hand });
    const float on = clamp01(ui.animate(l.always, 30));
    c.hairline(sheet.x + kEdge, foot - 6.25f, sheet.w - 2 * kEdge, gray(255, kHair));
    glass::symbol(c, Point{ sheet.x + 25, r.center().y }, symbol_of(s.place->scope), 12, mix(gray(255, 0.62f), fade(kGreen, kInk), on));
    const std::string label = l.always && n ? std::format("Always send {} → {}", s.place->label, rows[static_cast<size_t>(l.selected)]->name()) : "Always send from " + s.place->label;
    const Rect        flip  = r.at_right({ 34, 20 }, 8), text{ sheet.x + 38, r.y, flip.x - 12 - sheet.x - 38, r.h };
    c.text(text, label, width(label, kLead) > text.w ? kSmall : kLead, gray(255, 0.74f + 0.22f * on));
    green_switch(ui, flip, l.always);
    if (t.clicked) l.always = !l.always;
}

void Island::draw_editor(Ui & ui, Face & f, Rect sheet) {
    Canvas &     c    = ui.canvas();
    const Rule & rule = *f.state.rule;
    Sheet &      now  = f.sheet;
    const auto line = [&](float at) { c.fill({ sheet.x, at, sheet.w, 0.5f }, gray(255, kHair)); };
    float      y    = sheet.y + 3;
    const auto head = [&](std::string_view text) { c.text({ sheet.x + kEdge, std::exchange(y, y + kTitle) + 2, 200, kTitle }, text, kHead, gray(255, 0.60f)); };
    const auto row  = [&](bool on, std::string_view label, std::string_view detail, const Image & picture, std::string_view symbol) {
        const Rect    r = Rect{ sheet.x + kPopPad, std::exchange(y, y + kOption + kSpace), sheet.w - 2 * kPopPad, kOption };
        const float   lit = clamp01(ui.animate(on, 30)), left = sheet.x + 49, wide = r.right() - (on ? 32 : 13) - left;
        const Control b = control(ui, r, label, { .on = on, .bare = lit > 0, .radius = 16 });
        c.box(r, gray(255, 0.15f * lit), { gray(255, 0.09f * lit), 0.5f }, 16);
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
            if (const auto & o = rule.scopes[i]; row(i == now.scope, o.label, o.detail, i < f.icons.size() ? f.icons[i] : Image(), symbol_of(o.scope))) now.scope = i;
        y += 6 - kSpace;
        head("Send to");
        for (size_t i = 0; i < rule.targets.size(); ++i)
            if (const auto & o = rule.targets[i]; row(i == now.target, o.label, o.detail, {}, o.folder ? "folder" : "bubble.left")) now.target = i;
    }

    line(foot.y);
    Rect                   in     = foot.inset(kPopPad);
    const bool             other  = now.scope != rule.scope || now.target != rule.target;
    const std::string_view yes    = !rule.saved ? "Save rule" : other ? "Update rule" : "Done", no = rule.saved ? "Remove rule" : "Cancel";
    const Control          commit = control(ui, in.cut_right(width(yes) + 28), yes, { .fill = Fill::solid });
    const Control          leave  = control(ui, in.cut_left(width(no) + 26), no, { .low = true, .bare = rule.saved });
    if (rule.saved) c.fill(leave.rect, fade(kRed, leave.touch.press ? 0.24f : leave.touch.hover ? 0.14f : 0), kButton / 2);
    c.text(commit.rect, yes, kBody, commit.ink, Align::center);
    c.text(leave.rect, no, kBody, rule.saved ? fade(kCoral, leave.touch.hover ? 1 : 0.90f) : leave.ink, Align::center);

    const size_t n = rule.scopes.size();
    if (!now.open) return;
    if (ui.key(key::down) && n) now.scope = (now.scope + 1) % n;
    if (ui.key(key::up) && n) now.scope = (now.scope + n - 1) % n;
    if (commit.clicked || ui.key(key::enter)) {
        if (!rule.saved || other) then_ = [this, a = now.scope, b = now.target] { remember(a, b); };
        open(false);
    } else if (leave.clicked || ui.key(key::escape)) {
        if (rule.saved && leave.clicked) then_ = [this] { forget(); };
        open(false);
    }
}

}  // namespace cex::annotate
