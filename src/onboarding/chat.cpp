#include "chat.hpp"

#include <ranges>

#include "effects.hpp"

namespace cex::guide {
namespace {

constexpr float kFace = 24, kGap = 6, kName = 14, kReaction = 14, kDotsHeight = 27, kNoticeHeight = 22, kFade = 28;
constexpr Type  kWords{ type::field.font, 17 };

// How far a change is that happened `since` seconds ago.
float moved(const Pen & p, float since) { return since < 0 ? 0 : p.still ? 1 : spring(since, .34f); }

void draw_face(Pen & p, Rect r, const Person & person, const ui::Image & photo) {
    if (person.name == "Jay" && photo) {
        p.image(r, photo, r.w / 2);
        return p.stroke(ui::Path().ellipse(r.inset(.25f)), p.c.line, .5f);
    }
    const Hue   hue  = p.c.hue(person.tint);
    const float line = .6f * r.w;
    p.box(r, r.w / 2, hue.fill, p.c.line);
    Type initial = type::sender;
    initial.font.size = .46f * r.w, initial.line = line;
    p.text({ r.center().x, r.center().y - line / 2 }, person.name.substr(0, 1), initial, hue.ink, Align::center);
}

// The marks are drawn on a grid of 16 units around `at`.
void draw_mark(Pen & p, Mark mark, Point at, Color back) {
    constexpr float kScale = .875f;
    const auto      group  = p.pose({ .scale = kScale, .dx = at.x - 8 * kScale, .dy = at.y - 8 * kScale });
    const Color     ink    = p.c.muted;
    switch (mark) {
        case Mark::heart:
            return p.fill(ui::Path().move({ 8, 14.4f }).curve({ .6f, 9.7f }, { 1, 2 }, { 5, 2 }).curve({ 6.6f, 2 }, { 7.5f, 3 }, { 8, 4.3f }).curve({ 8.5f, 3 }, { 9.4f, 2 }, { 11, 2 }).curve({ 15, 2 }, { 15.4f, 9.7f }, { 8, 14.4f }), p.c.danger);
        case Mark::thumbs_up:
            p.fill({ 1.4f, 7.2f, 3, 7.6f }, ink);
            p.fill(ui::Path().move({ 5.4f, 7.4f }).line({ 7.8f, 2.4f }).quad({ 8.5f, .9f }, { 9.9f, 1.5f }).quad({ 11.2f, 2.2f }, { 10.7f, 4.1f }).line({ 10.2f, 6.2f }).line({ 13.4f, 6.2f }).quad({ 15.3f, 6.3f }, { 14.9f, 8.3f })
                       .line({ 14, 13.5f }).quad({ 13.6f, 15 }, { 12, 15 }).line({ 5.4f, 15 }).close(), ink);
            for (const float y : { 8.9f, 10.9f, 12.8f }) p.line({ 12, y }, { 15.6f, y }, back, .8f / kScale);
            return;
        case Mark::bang:
            for (const float x : { 5.6f, 10.9f }) {
                p.fill(ui::Path().move({ x - .9f, 10 }).curve({ x - 1.5f, 8.2f }, { x - 1.95f, 6 }, { x - 1.95f, 3.6f }).curve({ x - 1.95f, 2.5f }, { x - 1.1f, 1.65f }, { x, 1.65f })
                           .curve({ x + 1.1f, 1.65f }, { x + 1.95f, 2.5f }, { x + 1.95f, 3.6f }).curve({ x + 1.95f, 6.2f }, { x - .2f, 8.2f }, { x - .9f, 10 }), ink);
                p.dot({ x - 1.3f, 13.2f }, 1.55f, ink);
            }
            return;
        case Mark::question:
            p.stroke(ui::Path().move({ 4.6f, 5.4f }).curve({ 4.6f, 1.6f }, { 11.6f, 1.4f }, { 11.4f, 5.2f }).curve({ 11.3f, 7.5f }, { 8.2f, 7.6f }, { 8.1f, 10 }), ink, 2.3f / kScale);
            p.dot({ 8.1f, 13.4f }, 1.6f, ink);
    }
}

// The reactions on the corner of a bubble. The newest one is on the corner and has the tail, and the others are behind it. `side` is -1 for the left.
void draw_reactions(Pen & p, std::span<const Scene::Reaction> all, Point corner, float side, float now) {
    for (size_t i = 0; i < all.size() && all[i].at <= now; ++i) {
        float behind = 0;
        bool  newest = true;
        for (const Scene::Reaction & later : all.subspan(i + 1))
            if (later.at <= now) behind += p.still ? 1 : spring(now - later.at, .3f), newest = false;
        const float since = now - all[i].at, pop = p.still ? 1 : spring(since, .36f, .42f);
        const Point at{ corner.x + side * (1 + 11 * behind), corner.y - 6 };
        const auto  group = p.pose({ .scale = .2f + .8f * pop, .alpha = p.still ? since / .15f : pop }, { at.x + 2 * side, at.y + 2 });
        const std::pair<float, float> bubbles[]{ { 0, 12 }, { 8.04f, 2.4f }, { 12.72f, 1.44f } };  // How far away, and the radius.
        for (const float rim : { 2.f, 0.f })
            for (const auto & [away, radius] : std::span(bubbles).first(newest ? 3 : 1)) p.dot({ at.x + side * away, at.y + away }, radius + rim, rim > 0 ? p.sheet() : p.c.layer4);
        draw_mark(p, all[i].mark, at, p.c.layer4);
    }
}

// A line in its place above `bottom`.
struct Placed {
    const ChatLine *              line;
    std::vector<std::string_view> rows;
    float                         bottom, height, come, off;
};

void draw_line(Pen & p, const Placed & at, Rect thread, const Script & script, float now, const ui::Image & photo) {
    const Look &     c    = p.c;
    const ChatLine & l    = *at.line;
    const bool       mine = l.who == kYou, faced = !mine && !script.group.empty();
    const auto       dimmed = p.dim(p.sheet(), l.light);
    const auto       moves  = p.pose({ .scale = p.still ? 1 : 1 - .05f * at.off, .dy = p.still ? 0 : 10 * (1 - at.come) - 8 * at.off, .alpha = at.come * (1 - at.off) }, { thread.center().x, at.bottom - at.height / 2 });
    if (l.who == kNotice) {
        const float w = width(l.text, type::small_strong) + 24;
        p.box({ thread.center().x - w / 2, at.bottom - kNoticeHeight, w, kNoticeHeight }, 11, l.good ? c.ok_back : c.danger_back, l.good ? c.ok_line : c.danger_line);
        return p.say({ thread.center().x, at.bottom - 17 }, l.text, type::small_strong, l.good ? c.ok : c.danger, Align::center);
    }
    float words = 0;
    for (const std::string_view row : at.rows) words = std::max(words, width(row, kWords));
    const float foot = at.bottom - kName * moved(p, now - l.read), w = l.dots ? 50 : words + 22, h = l.dots ? kDotsHeight : 10 + kWords.line * static_cast<float>(at.rows.size());
    const float left = thread.x + (faced ? kFace + 7 : 0), fly = mine && !p.still ? 1 - spring(now - l.at, .4f) : 0;  // Your line leaves the message field for its place here.
    const Rect  box{ std::lerp(mine ? thread.right() - w : left, thread.x + 1, fly), std::lerp(foot - h, thread.y + 244, fly), w, h };
    const Color fill = mine ? c.bubble : c.dark ? c.layer2 : c.layer1;
    p.box(box, 13, fill, mine ? c.bubble_line : c.line);
    for (int i = 0; l.dots && i < 3; ++i) {
        const float turn = now * 1.7f - .22f * static_cast<float>(i), lit = clamp01(1 - 2 * std::abs(2 * (turn - std::floor(turn)) - .5f));
        p.dot({ box.x + 15 + 10 * static_cast<float>(i), box.y + 13.5f }, 3, mix(fill, c.muted, .35f + .65f * lit));
    }
    for (float y = box.y + 5; const std::string_view row : at.rows) p.say({ box.x + 11, y }, row, kWords, c.text), y += kWords.line;
    if (faced) {
        const Person & person = script.people[static_cast<size_t>(l.who)];
        if (l.first) p.say({ left + 12, box.y - kName }, person.name, type::small, c.faint);
        if (l.last) draw_face(p, { thread.x, foot - kFace, kFace, kFace }, person, photo);
    }
    if (now >= l.read) {
        const auto comes = p.pose({ .alpha = spring(now - l.read, .2f) });
        p.say({ thread.right(), at.bottom - 12 }, "Read", type::small_strong, c.muted, Align::right);
    }
    draw_reactions(p, l.reactions, { mine ? box.x : box.right(), box.y }, mine ? -1 : 1, now);
}

// The thread stands on its bottom. A new line pushes the others up, and a line that leaves lets them down.
std::vector<Placed> place_lines(const Pen & p, std::span<const ChatLine> lines, Rect thread, bool grouped, float now) {
    std::vector<Placed> out;
    float               bottom = thread.bottom();
    for (const ChatLine & l : lines | std::views::reverse) {
        if (l.at > now) continue;
        if (bottom < thread.y - 40) break;
        Placed at{ &l, {}, bottom, kNoticeHeight, 1, l.gone <= now ? spring(now - l.gone, .09f) : 0 };
        if (l.dots) {
            at.height = kDotsHeight;
        } else if (l.who != kNotice) {
            at.rows   = wrap(l.text, type::field, 306);
            at.height = 10 + kWords.line * static_cast<float>(at.rows.size()) + kName * moved(p, now - l.read) + (l.first && grouped ? kName : 0) + (l.reactions.empty() ? 0 : kReaction * moved(p, now - l.reactions.front().at));
        }
        if (l.who != kYou) at.come = spring(now - l.at, p.still ? .2f : .34f);
        bottom -= (at.height + kGap) * (moved(p, now - l.at) - moved(p, now - l.gone));
        out.push_back(std::move(at));
    }
    return out;
}

void draw_banner(Pen & p, Point right, std::string_view text, float now, float flare) {
    const Look & c = p.c;
    const float  w = 25 + width(text, type::small_strong);
    const Rect   r{ right.x - w, right.y, w, 18 };
    const auto   grown = p.pose({ .scale = 1 + .12f * flare }, r.center());
    if (flare > 0) p.cast(r, 9, { { 0, 14 * flare, .45f } }, c.danger, flare);
    p.box(r, 9, c.danger_back, c.danger_line);
    p.dot({ r.x + 10, r.y + 9 }, 3, mix(c.danger_back, c.danger, .725f + .275f * std::cos(now * kTurn / 1.6f)));
    p.say({ r.x + 18, r.y + 3 }, text, type::small_strong, c.danger);
}

}  // namespace

void draw_messages_icon(Pen & p, Point at) {
    const auto group = p.pose({ .dx = at.x, .dy = at.y });
    p.shade({ 0, 0, 32, 32 }, p.c.dark ? ui::rgb(0x12c905) : ui::rgb(0x00bd00), p.c.dark ? ui::rgb(0x17bb0d) : ui::rgb(0x00bd00), 7.2f);
    p.fill(ui::Path().ellipse({ 5.8f, 6.6f, 20.4f, 16.8f }), ui::kWhite);
    p.fill(ui::Path().move({ 9.2f, 19.3f }).quad({ 9.4f, 23.4f }, { 6.4f, 25.3f }).quad({ 10.8f, 25.1f }, { 13.5f, 22.2f }).close(), ui::kWhite);
}

void draw_field(Pen & p, Rect r, const Draft & draft, std::string_view hint) {
    const Look & c      = p.c;
    const auto   dimmed = p.dim(p.sheet(), draft.light);
    const Color  back   = c.dark ? c.page : c.layer1;
    p.box(r, 8, back, draft.focus ? c.focus : c.line_on(back, .102f));
    if (draft.hint) p.say({ r.x + 14.5f, r.y + 7 }, hint, type::field, c.faint);
    const auto  rows = wrap(draft.text, type::field, r.w - 24);
    const Point end{ r.x + 12 + (rows.back().empty() ? -1.5f : width(rows.back(), type::field)), r.y + 7 + type::field.line * static_cast<float>(rows.size() - 1) };
    for (float y = r.y + 7; const std::string_view row : rows) p.say({ r.x + 12, y }, row, type::field, c.text), y += type::field.line;
    if (draft.caret) draw_caret(p, end, type::field.line);
}

void draw_chat(Pen & p, Point at, const Chat & chat, float now, const ui::Image & photo, const Fn<void(Rect, float alpha)> & surface) {
    const auto     group  = p.pose({ .dx = at.x, .dy = at.y });
    const Look &   c      = p.c;
    const Script & script = *chat.script;
    if (script.faces) {
        // The first three people, close together.
        constexpr float kSmall = 17;
        constexpr Point kPlaces[]{ { 0, 2 }, { 20, 6 }, { 9, 22 } };
        for (size_t i = 0; i < 3; ++i) draw_face(p, { 14 + kPlaces[i].x * kSmall / 22, 14 + kPlaces[i].y * kSmall / 22, kSmall, kSmall }, script.people[i], photo);
    } else {
        draw_messages_icon(p, { 14, 15 });
    }
    const float x = script.faces ? 58 : 56;
    p.say({ x, 15 }, chat.title, c.name, c.text);
    p.say({ x, 35 }, script.group.empty() ? "iMessage" : script.group, type::small, c.faint);
    if (!chat.banner.empty()) draw_banner(p, { kChatWidth - 14, 16 }, chat.banner, now, chat.flare);

    const Rect thread{ 14, 58, kChatWidth - 28, 232 };
    const auto lines  = place_lines(p, chat.lines, thread, !script.group.empty(), now);
    const auto flies  = [&](const Placed & l) { return l.line->who == kYou && !p.still && now - l.line->at < .8f; };
    {
        const auto cut = p.ui.canvas().clip(thread);
        for (const Placed & l : lines | std::views::reverse)
            if (!flies(l)) draw_line(p, l, thread, script, now, photo);
        for (int i = 0; i < 7 && !lines.empty() && lines.back().bottom - lines.back().height < thread.y + kFade; ++i)
            surface({ thread.x, thread.y + 4 * static_cast<float>(i), thread.w, 4 }, 1 - smooth((static_cast<float>(i) + .5f) / 7));
    }
    const Rect field{ 14, 300, kChatWidth - 28, 14 + type::field.line };
    if (chat.draft.locked) {
        p.say({ field.center().x, field.center().y - type::small.line / 2 }, chat.draft.text, type::small, c.faint, Align::center);
    } else {
        draw_field(p, field, chat.draft, "iMessage");
    }
    for (const Placed & l : lines)
        if (flies(l)) draw_line(p, l, thread, script, now, photo);
}

Chat chat_at(const Scene & scene, float t) {
    Chat           chat{ .script = scene.script, .title = scene.script->title, .banner = scene.script->banner };
    const size_t   shown = scene.shown(t);
    const auto     dots_at = [&](const Scene::Dots & d) { return ChatLine{ .who = 0, .text = {}, .at = d.from, .gone = t >= d.to ? d.to : kNever, .dots = true, .last = true }; };
    const bool     writes  = std::ranges::any_of(scene.dots, [t](const Scene::Dots & d) { return d.from <= t && t < d.to; });
    size_t         dots    = 0;
    for (size_t i = 0; i <= shown; ++i) {
        // The dots stand before the line that follows them.
        for (; dots < scene.dots.size() && (i == shown || scene.dots[dots].from < scene.lines[i].at); ++dots)
            if (const Scene::Dots & d = scene.dots[dots]; d.from <= t && t < d.to + .3f) chat.lines.push_back(dots_at(d));
        if (i == shown) break;
        const Scene::Line & l = scene.lines[i];
        ChatLine            line{ .who = l.who, .text = l.text, .at = l.at, .light = scene.light(t, i), .read = l.read };
        line.first = i == 0 || scene.lines[i - 1].who != l.who;
        line.last  = i + 1 < shown ? scene.lines[i + 1].who != l.who : !(writes && l.who == 0);
        for (const Scene::Reaction & r : scene.reactions)
            if (r.line == i && r.at <= t) line.reactions.push_back(r);
        chat.lines.push_back(std::move(line));
    }
    if (scene.ended_at() <= t) {
        chat.draft = { .text = std::string(scene.script->locked), .locked = true };
    } else {
        const bool sent = std::ranges::any_of(scene.lines, [t](const Scene::Line & l) { return l.who == kYou && t >= l.at && t - l.at < .22f; }), typing = scene.typing(t);
        chat.draft      = { .text = scene.draft(t), .caret = typing, .focus = typing, .light = scene.field_light(t) };
        chat.draft.hint = chat.draft.text.empty() && !sent;
    }
    return chat;
}

}  // namespace cex::guide
