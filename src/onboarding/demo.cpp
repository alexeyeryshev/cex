// The demo: a reply that somebody types by hand, badly, and then the same reply with the voice. Also the short scenes while the user waits for the
// model.
#include "chat.hpp"
#include "guide.hpp"
#include "keyboard.hpp"

namespace cex::guide {
namespace {

constexpr Size  kStage{ 500, 540 };
constexpr Point kPill{ 250, 416 };
constexpr float kRewind = .48f, kCrowned = 3.05f, kRenamed = 3.4f, kFireworks = 3.7f;  // Seconds after the voice came, and after the reply went out.

// What the room says after the reply.
constexpr struct {
    float            at;
    int              who;
    std::string_view text;
} kCheers[]{
    { 1.3f, 0, "they're clapping. actual clapping" }, { 1.65f, 1, "ready, not dead. wiring $40M now" }, { 2, 2, "they can see your screen and they love it" }, { 2.35f, 3, "put that sentence on the deck" },
    { 2.7f, kNotice, "Jay made you CEO" }, { kCrowned, 0, "clearing MY desk. it's yours" }, { kRenamed, kNotice, "Jay named the conversation “Ready, Not Dead”" },
};
constexpr Mark kApplause[]{ Mark::heart, Mark::heart, Mark::bang, Mark::thumbs_up };

// The chat with the voice: the lines of the failure leave one by one, the reply comes in, and the room cheers.
Chat answered(const Play & play, float now, bool still) {
    const float  since = now - play.voice, sent = now - play.send, turned = spring(since, .32f), quiet = spring(sent, .32f);
    const bool   asks  = since >= kRewind && sent < 0;  // The dots of the open question.
    const auto   dots  = [&](float from, float to) { return ChatLine{ .who = 0, .text = {}, .at = from, .gone = now >= to ? to : kNever, .dots = true, .last = true }; };
    Chat         chat  = chat_at(play.scene, play.scene.end);
    const auto   asked = static_cast<size_t>(std::ranges::count_if(play.scene.lines, [](const Scene::Line & l) { return l.at < 0; })), all = chat.lines.size();
    for (size_t i = 0; i < all; ++i) {
        ChatLine & l = chat.lines[i];
        l.at         = -10;
        if (i >= asked) l.gone = play.voice + .045f * static_cast<float>(all - 1 - i);
        l.light = i < asked ? std::lerp(std::lerp(l.light, 1.f, turned), .65f, quiet) : std::lerp(l.light, .5f, turned);
        if (i + 1 == asked && since >= kRewind) l.last = !asks;
    }
    std::erase_if(chat.lines, [&](const ChatLine & l) { return l.gone < kNever && (still || now - l.gone > .5f); });
    if (since >= kRewind && sent < .3f) chat.lines.push_back(dots(play.voice + kRewind, play.send));
    chat.draft = { .hint = now < play.words.front().flight.start || sent >= .22f, .focus = now >= play.take && sent < 0, .light = 1 - .4f * quiet };
    if (since < .1f && !still) chat.draft = { .text = std::string(play.scene.script->locked), .locked = true };
    if (sent < 0) return chat;

    ChatLine reply{ .who = kYou, .text = std::string(Play::kReply), .at = play.send, .light = 1 - .2f * spring(sent - 1.3f, .32f) };
    for (size_t i = 0; i < std::size(kApplause); ++i) reply.reactions.push_back({ play.send + .3f + .2f * static_cast<float>(i), 0, kApplause[i] });
    std::erase_if(reply.reactions, [now](const Scene::Reaction & r) { return r.at > now; });
    chat.lines.push_back(std::move(reply));
    if (sent >= .4f && sent < 1.6f) chat.lines.push_back(dots(play.send + .4f, play.send + 1.3f));
    for (const auto & [at, who, text] : kCheers) chat.lines.push_back({ .who = who, .text = std::string(text), .at = play.send + at, .first = true, .last = true, .good = true });
    if (sent >= kRenamed) chat.title = "Ready, Not Dead";
    if (sent >= kCrowned) chat.banner = "You're presenting", chat.flare = still ? 0 : square(clamp01(1 - (sent - kCrowned) / .6f));
    return chat;
}

// The keys while somebody types, and later the shortcut that the user holds.
Keyboard keys_at(const Play & play, float now, std::span<const uint8_t> shortcut, bool still) {
    const float t = now - play.typing, since = now - play.voice, held = now - play.take, melt = still ? static_cast<float>(since >= 0) : smooth((since - .1f) / .9f);
    Keyboard    k{ .enter = still ? 1 : spring(now, .65f), .light = since < 0 ? play.scene.keys_light(t) : std::lerp(Scene::kKeysFrozen, .14f, melt), .hollow = melt * (1 - smooth((held - Play::kHeld - .74f) / .3f)) };
    if (since < 0) {
        for (size_t key = 1; key < k.depth.size(); ++key) k.depth[key] = play.scene.depth(t, static_cast<uint8_t>(key));
        k.flash = play.scene.flash(t);
        if (play.scene.caps_lock(t)) k.glow[keys::caps] = .9f;
        return k;
    }
    for (const uint8_t key : shortcut) {
        k.glow[key]  = held < 0 ? .85f * melt : held < Play::kHeld + .1f ? 1 : .22f + .48f * (1 - smooth((held - Play::kHeld) / .45f));
        k.depth[key] = ramp(held, 0, .022f) * (1 - ramp(held, Play::kHeld, Play::kHeld + .11f));
    }
    return k;
}

// The words between the pill and the message field, and the caret behind the last one that landed.
void draw_spoken(Pen & p, const Play & play, Point kick, float now) {
    float caret = -1.5f;
    bool  comes = false;
    for (size_t i = 0; i < play.words.size(); ++i) {
        const auto & [word, right, flight] = play.words[i];
        if (const auto rest = flight.at_rest(now, p.still)) draw_landed(p, word, type::field, flight.to + kick, *rest, now, i);
        if (now >= (p.still ? flight.start : flight.lands())) caret = right + 1.5f;
        if (!p.still && now >= flight.start && now < flight.lands() + .15f) comes = true;
    }
    if (now < play.take + Play::kHeld + .1f && !comes) draw_caret(p, { 14 + kChatWords.x + caret, kChatWords.y }, type::field.line);
    for (const Play::Word & w : play.words)
        if (const auto moment = p.still ? std::nullopt : w.flight.in_air(now)) draw_flying(p, w.text, type::strong, *moment);
}

// "VOICE-FIRST MODE" comes up over the keys, and the pill that takes its place swallows it.
void draw_call(Pen & p, Point middle, float t) {
    if (t < 0 || t >= .75f) return;
    constexpr std::string_view kCall = "VOICE-FIRST MODE";
    const float                come = smooth(t / .14f), gone = smooth((t - .51f) / .24f), bloom = t < .14f ? .6f + .48f * come : 1 + .08f * std::exp((.14f - t) / .12f), w = 82 + width(kCall, type::call);
    const Rect                 r{ middle.x - w / 2, middle.y - 27, w, 54 };
    const auto                 group = p.pose({ .scale = p.still ? 1 : bloom * (1 - .8f * gone), .dy = p.still ? 0 : 24 * gone, .alpha = come * (1 - gone) }, middle);
    p.cast(r, 14, { { 6, 26, .6f } }, p.c.accent);
    p.box(r, 14, p.c.accent, p.c.line_on(p.c.accent, .102f));
    p.icon(Icon::microphone, { r.x + 22, middle.y - 13 }, 26, p.c.base);
    p.text({ r.x + 60, middle.y - 17 }, kCall, type::call, p.c.base);
}

}  // namespace

void Guide::demo(Pen & p, const Show & s, const Pill & pill) {
    const Look &    c    = p.c;
    const Play &    play = *flow_.play;
    const float     now = s.now, since = now - play.voice, held = now - play.take, sent = now - play.send, y = s.h / 2 - 332;
    const bool      voice = since >= 0;
    const Rect      card{ 14, 0, kChatWidth, chat_height() };
    const Pose      stage{ .dx = s.middle() - kStage.w / 2, .dy = y + 80 };
    const Fireworks fireworks(card, sent - kFireworks, s.still);

    // The title turns over with the act.
    const auto act = [&](bool talks, const Pose & pose) {
        const auto             group = p.pose(pose, { s.middle(), y + 32 });
        const std::string_view title = talks ? "With Cex" : "Without Cex", mode = talks ? "Voice-first mode" : "Keyboard mode";
        const Color            ink = talks ? ui::kWhite : c.muted;
        const float            title_w = width(title, c.title), chip_w = 40 + width(mode, type::stamp), x = s.middle() - (title_w + 12 + chip_w) / 2;
        const Rect             chip{ x + title_w + 12, y + 4, chip_w, 24 };
        p.say({ x, y - .5f }, title, c.title, c.text);
        p.box(chip, 12, talks ? c.accent : c.raised, c.line);
        p.icon(talks ? Icon::microphone : Icon::keyboard, { chip.x + 10, chip.y + 5 }, 14, ink);
        p.say({ chip.x + 30, chip.y + 4 }, mode, type::stamp, ink);
        if (talks) p.keys_line({ s.middle(), y + 52 }, verb(), labels(), "and say it.", held < Play::kHeld + .1f ? ramp(held, 0, .06f) : 0);
    };
    const float opened = spring(s.still ? now : now - .09f, s.still ? .2f : .28f), off = spring(since, .14f), on = spring(since - .09f, .28f);
    if (since < .4f) act(false, { .scale = s.still ? 1 : .98f + .02f * (opened + off), .alpha = opened * (1 - off) });
    if (voice) act(true, { .scale = s.still ? 1 : .98f + .02f * on, .alpha = on });
    {
        const auto           group = p.pose(stage);
        std::vector<uint8_t> shortcut;
        for (const Cap & cap : caps()) shortcut.push_back(cap.key);
        const float    risen = !voice ? 0 : s.still ? 1 : spring(since - .64f, .34f);
        Layer          sparks = fireworks.start(p, painter), talk = start_pill(p, pill, { kPill.x, kPill.y + 10 * (1 - risen) }, 1.05f, risen);
        const Keyboard keys  = keys_at(play, now, shortcut, s.still);
        const Point    shake = s.still || voice ? Point{} : play.scene.shudder(now - play.typing);
        keys.draw(p, { 14 + shake.x, 368 + 14 * (1 - keys.enter) + (s.still ? 1 : smooth((since - .1f) / .9f)) * 6 * static_cast<float>(voice) + shake.y });
        talk.draw(p);

        // Everything that lands on the card throws it.
        Point kick{ s.still || voice ? 0 : play.scene.knock(now - play.typing), 0 };
        if (!s.still)
            for (const Play::Word & w : play.words) kick = kick + w.flight.kick(now - w.flight.lands(), 14, 7, .55f);
        const float come = spring(now, s.still ? .2f : .3f);
        {
            const auto lands = p.pose({ .scale = s.still ? 1 : .98f + .02f * come, .dx = kick.x, .dy = kick.y + (s.still ? 0 : 14 * (1 - come)), .alpha = come }, { kStage.w / 2, 173 });
            const std::vector<Glow> light = fireworks.on(c, p.sheet());
            const float             t     = voice ? now : now - play.typing;
            lit_sheet(p, card, kChatRadius, light);
            draw_chat(p, { card.x, card.y }, voice ? answered(play, now, s.still) : chat_at(play.scene, t), t, photo, [&](Rect r, float alpha) { lit_fill(p, r, fade(p.sheet(), alpha), 0, light); });
        }
        if (held >= 0 && sent < 0) draw_spoken(p, play, kick, now);
        draw_call(p, kPill, since - .36f);
        draw_confetti(p, { 0, 0, kStage.w, kStage.h }, sent - kRenamed);
        sparks.draw(p);
    }
    if (const float up = skip_since(s); up >= 0) {
        constexpr ButtonLook kSkip{ .kind = Kind::faint, .arrow = 12, .height = 24, .pad = 9, .radius = 4, .font = type::small, .gap = 4 };
        const auto           comes = p.pose({ .alpha = spring(up, .6f) });
        if (p.button({ s.middle() - width("Skip", kSkip) / 2, y + 640 }, "Skip", kSkip)) flow_.next();
    }
}

// --- "Without Cex", while the model is on its way ---------------------------------------------------------------

void Guide::sketch(Pen & p, const Show & s) {
    if (!flow_.sketch) return;
    const Scene & scene = *flow_.sketch;
    const float   t = flow_.sketch_time(), top = (s.h - 84 - chat_height()) / 2;
    const Rect    card{ s.middle() - kChatWidth / 2, top + 84, kChatWidth, chat_height() };
    const auto    all = p.pose({ .alpha = s.landed() });
    {
        const auto group = p.pose(s.rise(0));
        heading(p, s, top, "Without Cex", scene.script->lead, 43);
    }
    const auto group = p.pose({ .alpha = spring(s.now, .3f) });
    p.sheet(card, kChatRadius);
    draw_chat(p, { card.x, card.y }, chat_at(scene, t), t, photo, [&](Rect r, float alpha) { p.fill(r, fade(p.sheet(), alpha)); });
}

}  // namespace cex::guide
