// The page of the practice: the count, the pill, the messages with the words on their way to them, the lightning, and the score. The rules are in
// `practice.hpp`.
#include "chat.hpp"
#include "guide.hpp"

namespace cex::guide {
namespace {

constexpr float kDrifts = 1.7f, kFold = .45f;  // How long a message drifts in, and how long the score folds away.

float folded(const Practice & g, float now) { return clamp01((now - g.kept()) / kFold); }
// The count at the top left, "3 destroyed". The score folds into it.
Rect  count_rect(int count) { return { 24, 7.5f, 32 + width(std::to_string(count), type::tally) + width("destroyed", type::small), 28 }; }
float count_in(float fold, bool still) { return still ? smooth(fold * kFold / .3f) : smooth((fold - 1) * kFold / .08f + 1); }

void draw_count(Pen & p, const Practice & g, float now) {
    const int count = g.burnt(now);
    float     shown = 1, since = 100;
    if (g.score() && now >= g.score()->at) shown = g.playing() ? count_in(folded(g, now), p.still) : 1 - smooth((now - g.score()->at) / .18f);
    if (count == 0 || shown <= .005f) return;
    for (const Round & r : g.rounds())
        if (now >= r.burst()) since = std::min(since, now - r.burst());
    const std::string number = std::to_string(count);
    const Rect        r      = count_rect(count);
    const float       up     = spring(since, .3f), pop = p.still ? 0 : std::exp(-7 * since) * std::max(std::cos(22 * since), 0.f);
    const auto        group  = p.pose({ .scale = 1 + .12f * pop, .alpha = shown }, r.center());
    p.box(r, r.h / 2, p.c.raised, p.c.line);
    p.say({ r.x + 20 + width(number, type::tally), r.y + 8 }, "destroyed", type::small, p.c.muted);
    const auto falls = p.pose({ .dy = p.still ? 0 : -8 * (1 - up), .alpha = up });
    p.say({ r.x + 12, r.y + 5 }, number, type::tally, p.c.glow(.7f));
}

// The pill while nobody speaks. From time to time its keys go down, to show how it works.
void draw_idle(Pen & p, std::string_view verb, std::span<const std::string> keys, float beckons, float now) {
    constexpr float        kEvery = 2.6f;
    const std::string_view state = "Not recording", after = verb == "Hold" ? "to answer" : "to start";
    const float            phase = now - kEvery * std::floor(now / kEvery), dip = beckons < .5f ? 0 : smooth((phase - 1.2f) / .05f) * (1 - smooth((phase - 1.38f) / .12f)), glow = beckons * (.5f - .5f * std::cos(kTurn * phase / kEvery));
    const float            state_w = width(state, type::small), verb_w = width(verb, type::lead), keys_w = Pen::tray_width(keys), w = 75.5f + state_w + verb_w + keys_w + width(after, type::lead);
    const float            x = kPracticePill.x - w / 2, y = kPracticePill.y, rule = x + 37 + state_w;
    const Look &           c = p.c;
    p.box({ x, y - 17, w, 34 }, 17, c.base, mix(c.base, c.faint, .25f + .35f * glow));
    p.border({ x + 14, y - 3.5f, 7, 7 }, 3.5f, c.faint, 1.5f);
    p.say({ x + 29, y - 6 }, state, type::small, c.faint);
    p.fill({ rule, y - 7, .5f, 14 }, c.line);
    p.say({ rule + 8.5f, y - 11 }, verb, type::lead, c.text);
    p.tray({ rule + 16.5f + verb_w, y - 14 }, keys, dip);
    p.say({ rule + 24.5f + verb_w + keys_w, y - 11 }, after, type::lead, c.text);
}

// --- Messages ---------------------------------------------------------------------------------------------------

void draw_letter(Pen & p, const Round & r, bool lit, bool speaks, bool sent) {
    const Look &   c      = p.c;
    const Letter & letter = *r.letter;
    const Color    paper  = c.dark ? c.page : c.layer1;
    const Rect     field{ 14, r.reply_y(), 376, r.size().h - r.reply_y() - 14 };
    p.sheet({ 0, 0, kLetterWidth, r.size().h }, 16);
    if (letter.slack()) {
        p.fill({ 14, 14, 32, 32 }, ui::rgb(0x2f1e31), 7.2f);
        p.text({ 30, 19 }, "#", type::mark, ui::kWhite, Align::center);
    } else {
        draw_messages_icon(p, { 14, 14 });
    }
    p.text({ 56, 14 }, letter.slack() ? "Slack" : "Messages", type::small, c.muted);
    p.text({ 390, 14 }, "now", type::small, c.faint, Align::right);
    p.say({ 56, 27 }, letter.place.empty() ? std::string(letter.from) : std::format("{} in {}", letter.from, letter.place), c.name, c.text);
    for (float y = 48; const std::string_view line : r.body()) p.say({ 56, y }, line, type::ui, c.text), y += type::ui.line;
    p.box(field, 8, paper, lit && !sent ? c.focus : c.line_on(paper, .102f));
    if (!speaks) p.text({ field.x + 14.5f, field.y + 7 }, letter.slack() ? "Reply in thread" : "iMessage", type::field, c.faint);
    if (!sent) return;
    p.text({ field.right() - 12, field.bottom() - 23 }, "Sent", type::note, c.ok, Align::right);
    p.icon(Icon::check, { field.right() - 34 - width("Sent", type::note), field.bottom() - 23 }, 16, c.ok);
}
void draw_certificate(Pen & p, bool lit, bool speaks) {
    const Look & c = p.c;
    p.sheet({ 0, 0, kLetterWidth, kCertificateHeight }, 16);
    p.text({ 16, 14 }, "Cex", type::small, c.muted);
    p.say({ 16, 28 }, "Certificate of completion", type::strong, c.text);
    p.say({ 16, 50 }, "I hereby certify that I have completed Cex onboarding.", type::ui, c.text);
    p.fill({ 16, kSignY + 32, kLetterWidth - 32, 1 }, lit ? c.focus : c.line_on(p.sheet(), .102f));
    if (!speaks) p.text({ 16, kSignY + 6 }, "Sign by saying your name", type::ui, c.faint);
}

// A card drifts in, lights up when it is its turn, takes the words, and burns.
void draw_round(Pen & p, const Practice & g, const Round & r, const Strike * strike, float now) {
    const Look & c     = p.c;
    const float  age   = now - r.arrive, turn = now - r.lit, burns = now - r.burst(), clear = g.clear(r, now);
    if (age < 0 || clear <= 0 || burns >= (p.still ? .3f : Strike::kBurns + .05f)) return;
    const float lit = smooth(turn / (p.still ? .18f : .32f)), charge = p.still ? 0 : smooth((now - r.strike) / .12f + 1);

    // Each word that lands throws the card and lights it up.
    Point knock;
    float flash  = charge;
    bool  speaks = false, sent = r.answered;
    for (const Round::Word & w : r.words) {
        const Flight & f     = w.flight;
        const float    since = now - f.lands();
        const bool     soft  = f.force < .36f;
        speaks = speaks || (p.still ? now >= f.start : since >= -.2f);
        sent   = sent && since >= 0;
        if (p.still || since < 0) continue;
        knock = knock + f.kick(since, soft ? std::lerp(16.f, 34.f, f.force / .36f) : std::lerp(48.f, 130.f, f.force), 8.5f, .52f);
        flash = std::max(flash, (soft ? .12f : std::lerp(.22f, .55f, f.force)) - 7.5f * since);
    }
    const float left = p.still ? 0 : square(square(1 - clamp01(age / kDrifts))), gone = p.still ? clamp01(burns / .3f) : 0;
    const Size  size = r.size();
    const Point at{ r.home.x + r.from.x * left + std::clamp(knock.x, -10.f, 10.f), r.home.y + r.from.y * left + std::clamp(knock.y, -10.f, 10.f) };
    {
        const auto moves = p.pose({ .scale = p.still ? 1 : std::lerp(std::lerp(.97f, 1.f, lit), Strike::kSwell, charge), .dx = at.x, .dy = at.y }, { size.w / 2, size.h / 2 });
        const auto comes = p.dim(c.page, clear * std::lerp(.55f, 1.f, lit) * smooth(p.still ? age / .35f : age / kDrifts / .4f) * (1 - gone));
        if (turn >= 0) {
            const float breath = lit * (p.still || sent ? 1 : .78f + .22f * std::sin(3.4f * turn) * g.beckons(now));
            const Rect  ring{ -2, -2, size.w + 4, size.h + 4 };
            p.cast(ring, 18, { { 0, 30, .2f } }, c.glow(.6f), breath);
            p.border(ring, 18, fade(c.glow(.6f), .75f * breath), 1);
        }
        {
            const float sway  = p.still ? 0 : (.5f - .5f * std::cos(kTurn * (now / 5 + .37f * static_cast<float>(r.n)))) * g.beckons(now) * (1 - smooth(turn / .16f));
            const auto  sways = p.pose({ .dy = -2.5f * sway });
            r.letter ? draw_letter(p, r, turn >= 0, speaks, sent) : draw_certificate(p, turn >= 0, speaks);
        }
        for (size_t i = 0; i < r.words.size(); ++i)
            if (const auto rest = r.words[i].flight.at_rest(now, p.still)) draw_landed(p, r.word(i), r.font(), r.place(r.words[i]), *rest, now, i);
        const float glare = strike ? strike->glare(now) * (c.dark ? 1 : .45f) : 0;
        flash *= 1 - smooth(burns / .12f);
        if (!p.still) p.flash({ 0, 0, size.w, size.h }, 16, c.glow(std::lerp(.75f, 1.f, std::min(glare, 1.f))), std::min(std::max(.35f * flash, .55f * glare), .6f));
    }
    if (strike && burns >= 0) strike->fire(p, { at.x + size.w / 2, at.y + size.h / 2 }, now);
}

// The strikes shake the whole stage.
Point shaken(const Practice & g, float now) {
    float trauma = 0;
    Point out;
    for (const Round & r : g.rounds()) {
        const float since = now - r.burst();
        if (since < 0 || since >= 1.6f || r.words.empty()) continue;
        trauma += .42f * std::lerp(.6f, 1.25f, r.heat) * std::exp(-2.6f * since);
        out = out + r.words.back().flight.kick(since, 520 * r.heat, 6, .5f);
    }
    const float far = 18 * square(std::min(trauma, 1.f));
    return out + Point{ far * (.6f * std::sin(47 * now) + .4f * std::sin(83 * now + 1.3f)), far * (.6f * std::sin(53 * now + 2.1f) + .4f * std::sin(71 * now + .4f)) };
}

// What helps after a dictation without words.
std::string_view hint(const Practice & g, bool holds, bool offers_tap) {
    if (offers_tap) return "Rather not hold it? Tap to start, tap again to stop.";
    switch (g.phase()) {
        case Practice::Phase::too_short:
            if (holds) return "Keep holding the shortcut while you talk, then let go.";
            [[fallthrough]];
        case Practice::Phase::nothing_heard: return "Cex didn't hear any words. Try again a little louder.";
        case Practice::Phase::failed: return "That didn't work. Try again.";
        case Practice::Phase::transcribing: return "Typing what you said…";
        default: return "";
    }
}

}  // namespace

void Guide::practice(Pen & p, const Show & s, const Pill & pill) {
    const Practice & g     = *flow_.practice;
    const Look &     c     = p.c;
    const float      now   = s.now, middle = kPracticeStage.w / 2;
    const Point      shake = s.still ? Point{} : shaken(g, now);
    const auto       stage = p.pose({ .dx = (s.w - kPracticeStage.w) / 2 + shake.x, .dy = (s.h - kPracticeStage.h) / 2 + shake.y, .alpha = spring(now, .24f) });
    const bool       live  = std::exchange(p.live, p.live && !g.scored(now));
    // The heading and the pill make way for the score.
    const float      chrome = g.score() ? clamp01(1 - smooth((now - g.score()->at) / .18f) + smooth((now - g.kept()) / .18f)) : 1;

    // The map of a fire is ready before the lightning.
    const float scale = p.ui.canvas().scale();
    Lights      lights(c);
    if (p.ui.drawing() && !s.still) {
        std::erase_if(strikes_, [&](const auto & e) { return e.second.over(now) || e.first.second != scale; });
        for (const Round & r : g.rounds())
            if (r.answered && now < r.burst() + Strike::kLasts) strikes_.try_emplace({ r.n, scale }, r, scale).first->second.light_up(lights, c, now, g.clear(r, now));
    }
    Layer sparks = lights.start(p, painter), talk = start_pill(p, pill, kPracticePill, 1, chrome > .5f ? 1 : 0);
    draw_count(p, g, now);

    if (chrome > .005f) {
        constexpr ButtonLook        kDone, kTap{ Kind::plain };
        const std::vector<std::string> keys   = labels();
        const bool                  holds  = verb() == "Hold", offers_tap = holds && g.short_presses >= 2;
        const std::string_view      words  = hint(g, holds, offers_tap);
        const float                 turned = now - g.turned(), up = now - pill.turned;
        const auto                  group  = p.pose({ .alpha = chrome });
        p.say({ middle, 5.5f }, "With Cex", c.title, c.text, Align::center);
        if (flow_.world.engine == World::Engine::loading) p.say({ middle, 44 }, "Getting Cex ready to listen…", type::lead, c.muted, Align::center);
        else p.keys_line({ middle, 58 }, verb(), keys, "and answer the one that's lit.", g.holding() ? smooth(turned / .05f) : 1 - smooth(turned / .12f));
        if (p.button({ kPracticeStage.w - 24 - width("Done", kDone), 7.5f }, "Done", kDone)) return flow_.finish_practice();

        const float x = middle - (width(words, type::small) + (offers_tap ? 6 + width("Use tap to start", kTap) : 0)) / 2;
        p.say({ x, kPracticePill.y - (offers_tap ? 50 : 48) }, words, type::small, c.muted);
        if (offers_tap && p.button({ x + width(words, type::small) + 6, kPracticePill.y - 58 }, "Use tap to start", kTap)) return flow_.use_tap();
        {
            const float size  = pill.up ? 1 - spring(up, .3f) : spring(up, .3f), shown = pill.up ? 1 - spring(up, .12f) : spring(up, .35f);
            const auto  turns = p.pose({ .scale = s.still ? 1 : .92f + .08f * size, .alpha = shown }, kPracticePill);
            if (shown > .002f) draw_idle(p, verb(), keys, s.still ? 0 : g.beckons(now), now);
        }
    }
    talk.draw(p);

    for (const Round & r : g.rounds()) {
        const auto id     = p.ui.scope(static_cast<uint64_t>(r.n));
        const auto strike = strikes_.find({ r.n, scale });
        draw_round(p, g, r, strike != strikes_.end() ? &strike->second : nullptr, now);
    }
    size_t index = 0;
    for (const Round & r : g.rounds()) {
        for (size_t i = 0; i < r.words.size() && now < r.burst() && !s.still; ++i) {
            const Flight & f = r.words[i].flight;
            if (const auto moment = f.in_air(now)) draw_flying(p, r.word(i), r.heat > .7f ? type::fly_heavy : type::fly, *moment);
            draw_impact(p, f, index++, now);
        }
    }
    sparks.draw(p);
    p.live = live;
    score(p, s);
}

// --- The score --------------------------------------------------------------------------------------------------

namespace {

constexpr float kCardWidth = 432, kPad = 24, kRepliesY = 246, kRepliesMax = 150, kRepliesFade = 18;

// The replies on the score card, and where everything is.
struct ScoreCard {
    struct Line {
        std::string text;
        bool        mine;
        float       y;
    };
    std::vector<Line> lines;
    float             replies = 0, shown, sign_y, buttons_y;
    Rect              at;

    explicit ScoreCard(const Practice & g) {
        const auto add = [this](const std::string & text, bool mine) {
            const Type & t = mine ? type::ui : type::small;
            for (const std::string_view line : wrap(text, t, kCardWidth - 2 * kPad)) lines.push_back({ std::string(line), mine, replies }), replies += t.line;
        };
        for (const auto & [letter, text] : g.answers()) {
            if (replies > 0) replies += 10;
            add(std::format("{}: {}", letter->from, letter->body), false);
            replies += 2;
            add("You: " + text, true);
        }
        shown     = std::min(replies, kRepliesMax);
        sign_y    = kRepliesY + (shown > 0 ? shown + 16 : 0);
        buttons_y = sign_y + (g.signature().empty() ? 0 : 32 + 16);
        const float h = buttons_y + 28 + kPad;
        at = { (kPracticeStage.w - kCardWidth) / 2, std::max((kPracticeStage.h - h) / 2, 16.f), kCardWidth, h };
    }
};
std::string verdict(const Score & s) {
    if (s.burnt > s.best) return s.best > 0 ? std::format("New high score · best was {}", s.best) : "New high score";
    return s.burnt == s.best ? "Ties your best" : std::format("Your best is {}", s.best);
}

}  // namespace

float Guide::scroll_room() const {
    const ScoreCard card(*flow_.practice);
    return card.replies > kRepliesMax ? card.replies + kRepliesFade - kRepliesMax : 0;
}

// The card grows out of the certificate and counts the messages. When the user plays on, it folds into the count at the top.
void Guide::score(Pen & p, const Show & s) {
    Practice & g = *flow_.practice;
    if (!g.score() || s.now < g.score()->at || folded(g, s.now) >= 1) return;
    const Score &   score = *g.score();
    const Look &    c     = p.c;
    const ScoreCard card(g);
    const Rect      r     = card.at, count_at = count_rect(score.burnt);
    const Color     ember = c.glow(.7f);
    const float     age   = s.now - score.at, fold = folded(g, s.now), warm = std::exp(-age / .45f), back = clamp01(age / .6f) - 1;
    const float     away  = s.still ? 0 : square(square(back)), grown = s.still ? 1 : 1 + 2.4f * back * back * back + 1.4f * back * back;
    const bool      folds = fold > 0 && !s.still;
    const float     morph = !folds ? 0 : fold < .5f ? 4 * fold * fold * fold : 1 - 4 * (1 - fold) * (1 - fold) * (1 - fold), counted = count_in(fold, s.still);

    // Each message gives the number a kick when the number counts it.
    const float total = static_cast<float>(score.burnt), count = std::ceil(s.still ? total : smooth((age - .15f) / .6f) * total);
    const float turn  = .5f - std::sin(std::asin(1 - 2 * (count - 1) / std::max(total, 1.f)) / 3);
    const float kick  = s.still || count < 1 ? 0 : std::exp(-9 * std::max(age - .15f - .6f * turn, 0.f));
    const auto  draw_number = [&](Point at, float tone) {
        const std::string number = std::format("{:.0f}", count);
        const float       w      = width(number, type::score), light = clamp01((.45f + .35f * kick) * warm);
        const auto        kicks  = p.pose({ .scale = 1 + .1f * kick }, { at.x + w / 2, at.y + .8f * type::score.line });
        if (light > .01f) draw_glow(p, number, type::score, { at.x + w / 2, at.y + 41 }, type::score.font.size, 0, 12, ember, light_like(p.sheet(), ember, light), p.sheet());
        p.say(at, number, type::score, c.glow(tone));
    };

    const auto grows = p.pose({ .scale = std::lerp(.86f, 1.f, grown), .dx = r.x + (score.from.x - r.center().x) * away, .dy = r.y + (score.from.y - r.center().y) * away }, { r.w / 2, r.h / 2 });
    {
        const auto comes = p.pose({ .alpha = smooth(age / .11f) * (1 - counted) });
        const auto part  = [morph](float a, float b) { return std::lerp(a, b, morph); };
        const Rect box{ part(0, count_at.x - r.x), part(0, count_at.y - r.y), part(r.w, count_at.w), part(r.h, count_at.h) };
        const float radius = part(20, count_at.h / 2);
        if (warm > .02f) p.cast(box, radius, { { 0, 96, .16f } }, ember, warm);
        const Glow glow{ { box.x + .14f * box.w, box.y + .28f * box.h }, 240, .45f, hud::fade(hud::ink(ember), warm > .02f ? light_like(p.sheet(), ember, .12f * warm) : 0), 2 / 3.f };
        lit_sheet(p, box, radius, { &glow, 1 });
        if (folds) {
            const float tiny = type::tally.font.size / type::score.font.size;
            const auto  goes = p.pose({ .scale = part(1, tiny), .dx = part(kPad, count_at.x + 12 - r.x), .dy = part(60, count_at.y + (count_at.h - type::score.line * tiny) / 2 - r.y) });
            draw_number({}, part(.85f, .7f));
        }
    }
    const float shown = smooth((age - .11f) / .12f) * (s.still ? 1 - counted : 1 - smooth(fold * kFold / .1f));
    if (shown <= .003f) return;
    const auto  comes = p.pose({ .alpha = shown });
    const float what  = kPad + width(std::format("{:.0f}", count), type::score) + 16, inner = kCardWidth - 2 * kPad;
    const bool  high  = score.burnt > score.best;
    p.say({ kPad, 24 }, "Cex", type::strong, c.text);
    p.say({ kCardWidth - kPad, 28 }, "Onboarding complete", type::small, c.muted, Align::right);
    if (!folds) draw_number({ kPad, 60 }, .85f + .15f * kick);
    p.say({ what, 83 }, "messages destroyed", type::lead, c.text);
    p.say({ what, 107 }, verdict(score), high ? type::small_strong : type::small, high ? ember : c.muted);
    p.fill({ kPad, 154, inner, 1 }, c.line);
    p.fill({ kPad, 229, inner, 1 }, c.line);
    for (float x = kPad; const auto & [value, label] : { std::pair{ std::to_string(g.words()), "words said" }, { std::to_string(g.keys()), "keys typed" }, { std::format("{:.1f} s", g.seconds()), "start to finish" } }) {
        const auto id = p.ui.scope(label);
        p.say({ x, 171 }, value, type::tile, c.text);
        p.say({ x, 194 }, label, type::small, c.muted);
        x += 132;
    }
    {
        const Rect view{ kPad, kRepliesY, inner, card.shown };
        const auto cut = p.ui.canvas().clip(view);
        for (size_t i = 0; i < card.lines.size(); ++i) {
            const auto & [text, mine, line_y] = card.lines[i];
            const Type & t    = mine ? type::ui : type::small;
            const float  y    = view.y + line_y - g.scrolled(), seen = card.replies > card.shown ? clamp01((view.bottom() - y - t.line / 2) / kRepliesFade) : 1;
            const auto   id   = p.ui.scope(i);
            if (y + t.line > view.y && seen > 0) p.say({ kPad, y }, text, t, mix(p.sheet(), mine ? c.text : c.muted, seen));
        }
    }
    if (const std::string_view name = g.signature(); !name.empty()) {
        const float x = kPad + width("Signed", type::small) + 10;
        p.say({ kPad, card.sign_y + 14 }, "Signed", type::small, c.muted);
        p.say({ x, card.sign_y }, name, type::sign, c.text);
        p.fill({ x, card.sign_y + 31, 200, 1 }, c.line_on(p.sheet(), .102f));
    }
    constexpr ButtonLook kOn{ Kind::contrast }, kKeep{ Kind::plain };
    const float          x    = kCardWidth - kPad - width("Continue", kOn);
    const bool           live = std::exchange(p.live, p.live && g.scored(s.now));
    if (p.button({ x - 8 - width("Keep playing", kKeep), card.buttons_y }, "Keep playing", kKeep, p.sheet())) g.keep_playing(s.now);
    if (p.button({ x, card.buttons_y }, "Continue", kOn, p.sheet())) flow_.next();
    p.live = live;
}

}  // namespace cex::guide
