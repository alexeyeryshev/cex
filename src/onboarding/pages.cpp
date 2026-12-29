// The pages that set the app up: the model, the permissions, and the last page.
#include "guide.hpp"

#include "../base/text.hpp"
#include "../ui/glyph.hpp"

namespace cex::guide {
namespace {

constexpr float kCardWidth = 440;

// The card for rows.
void card(Pen & p, Rect r) {
    p.lift(r, 8, Lift::raised, p.c.page);
    p.box(r, 8, p.c.base, p.c.line);
}
void separator(Pen & p, Rect card, float y) { p.fill({ card.x + 16, y - .5f, card.w - 32, .5f }, p.c.line_on(p.c.base, .078f)); }

}  // namespace

// --- "Setting up Cex" and "Almost ready" ------------------------------------------------------------------------

namespace {
constexpr float            kGap = 22, kPillScale = 1.24f, kPillHeight = 62 * kPillScale, kHeading = 68, kBar = 220;
constexpr ButtonLook       kAnotherLook{ .height = 20, .pad = 10, .radius = 4, .font = type::small_strong };
constexpr std::string_view kAnother = "Watch another one";
}  // namespace

Guide::SetupParts Guide::setup_parts(const Show & s) const {
    constexpr float  kCopyWidth = 468;
    const bool       waits = s.page == Page::waiting, here = flow_.model_here();
    SetupParts       parts{ .failed = flow_.model_failed(), .way_out = false, .another = false, .why = {}, .note = {}, .bar = {} };
    std::string_view reason = parts.failed && flow_.world.download ? trim(flow_.world.download->error) : "";
    if (reason.empty()) reason = "The download stopped.";
    if (parts.failed) parts.why = wrap(reason, type::lead, kCopyWidth);
    parts.way_out = (parts.failed || (flow_.stalled() && !here)) && flow_.granted();
    if (parts.way_out) parts.note = wrap("Dictation won't work until you add a model in Settings.", type::note, kCopyWidth);
    parts.another = waits && !here && !parts.failed && flow_.more_sketches();

    const std::string status = percent();
    const float       w = waits ? kBar + (parts.another ? 18 + width(kAnother, kAnotherLook) : 0) : 49 + (here ? 22 + width("Ready", type::note) : width(status, type::percent) + (parts.failed ? 0 : 8 + width(amount(), type::meta)));
    // All parts are in the middle of the page, one below the other.
    const float above = kPillHeight + kGap + kHeading + kGap, h = waits ? 28 : 32;
    const float below = (parts.failed ? kGap + static_cast<float>(parts.why.size()) * type::lead.line + 12 + 28 : 0) + (parts.way_out ? kGap + 28 + 6 + static_cast<float>(parts.note.size()) * type::note.line : 0);
    parts.bar = { s.middle() - w / 2, (s.h - above - h - below) / 2 + above, waits ? kBar : w, h };
    return parts;
}
Rect Guide::download_rect(const Show & s) const { return s.page == Page::setup || s.page == Page::waiting ? setup_parts(s).bar : corner_rect(s); }

void Guide::setup(Pen & p, const Show & s, const Pill & pill) {
    const bool       waits = s.page == Page::waiting;
    const SetupParts parts = setup_parts(s);
    const Look &     c     = p.c;
    const float      head  = parts.bar.y - kGap - kHeading, foot = parts.bar.bottom() + kGap;

    const Pose rise = s.rise(0);
    Layer      talk = start_pill(p, pill, { s.middle(), head - kGap - kPillHeight / 2 + rise.dy }, kPillScale, rise.alpha * s.landed());
    {
        const auto group = p.pose({ .dy = rise.dy, .alpha = rise.alpha * s.landed() });
        heading(p, s, head, waits ? "Almost ready" : "Setting up Cex", waits ? "Finishing the speech model so Cex can hear you." : "", 43);
        if (!waits) {
            // The language is a button in the sentence. It takes the other one of the first two offers.
            const float before = width("Downloading", type::lead) + 7, w = 20 + width(language(), type::strong), x = s.middle() - (before + w + 7 + width("speech model", type::lead)) / 2;
            const Rect  chip{ x + before, head + 41, w, 26 };
            p.say({ x, head + 43 }, "Downloading", type::lead, c.muted);
            const ui::Touch t = p.touch(chip, { .label = language() });
            p.lift(chip, 13, Lift::neutral, c.page);
            p.box(chip, 13, c.line_on(c.raised, t.press ? .102f : t.hover ? .059f : 0), c.line_on(c.raised, .063f));
            p.text({ chip.center().x, chip.y + 3 }, language(), type::strong, c.text, Align::center);
            p.say({ chip.right() + 7, head + 43 }, "speech model", type::lead, c.muted);
            if (t.clicked && flow_.world.choices.size() > 1) return flow_.pick(flow_.world.choices[flow_.chosen().multilingual ? 0 : 1]);
        }
    }
    talk.draw(p);
    if (!s.flown) download(p, s, parts);
    if (parts.failed) {
        for (float y = foot; const std::string_view line : parts.why) p.say({ s.middle(), y }, line, type::lead, c.muted, Align::center), y += type::lead.line;
        const int pressed = button_row(p, { s.middle(), foot + static_cast<float>(parts.why.size()) * type::lead.line + 12 }, { { "Use a model file…", {} }, { "Try again", {} } });
        if (pressed == 0) return flow_.choose_file();
        if (pressed == 1) return flow_.retry();
    }
    if (parts.way_out) {
        const float y = foot + (parts.failed ? static_cast<float>(parts.why.size()) * type::lead.line + 12 + 28 + kGap : 0);
        if (button_row(p, { s.middle(), y }, { { "Continue without a model", { Kind::plain } } }) == 0) return flow_.leave(true);
        for (float line = y + 34; const std::string_view words : parts.note) p.say({ s.middle(), line }, words, type::note, c.muted, Align::center), line += type::note.line;
    }
}

// A bar while the user waits for the download, else a capsule. It flies in from the top of the page before.
void Guide::download(Pen & p, const Show & s, const SetupParts & parts) {
    const Look & c   = p.c;
    Rect         bar = parts.bar;
    if (s.from) {
        const float u = spring(s.now, .42f);
        bar = { std::lerp(s.from->x, bar.x, u), std::lerp(s.from->y, bar.y, u), std::lerp(s.from->w, bar.w, u), std::lerp(s.from->h, bar.h, u) };
    }
    const auto group = p.pose(s.from ? Pose{} : s.rise(2, 6));
    if (s.page == Page::waiting) {
        p.fill({ bar.x, bar.y, bar.w, 4 }, c.line, 2);
        p.fill({ bar.x, bar.y, bar.w * fraction(), 4 }, c.muted, 2);
        const auto  comes = p.pose({ .alpha = s.landed() });
        const float left  = flow_.seconds_left();
        p.say({ bar.x, bar.y + 12 }, amount() + (left <= 0 ? "" : left < 50 ? " · less than a minute left" : std::format(" · about {} min left", std::max(static_cast<int>(left / 60 + .5f), 1))), type::clock, c.faint);
        if (parts.another && p.button({ bar.x + kBar + 18, bar.y + 4 }, kAnother, kAnotherLook)) flow_.watch_another();
        return;
    }
    p.box(bar, bar.h / 2, c.raised, c.line);
    p.meter({ bar.x + 10, bar.y + 7 }, 18, fraction());
    if (flow_.model_here()) {
        p.icon(Icon::check, { bar.x + 36, bar.y + 8 }, 16, c.ok);
        return p.say({ bar.x + 58, bar.y + 8 }, "Ready", type::note, c.ok);
    }
    p.say({ bar.x + 36, bar.y + 7 }, percent(), type::percent, c.text);
    if (!parts.failed) p.say({ bar.x + 44 + width(percent(), type::percent), bar.y + 7 }, amount(), type::meta, c.muted);
}

// --- "Choose a speech model" ------------------------------------------------------------------------------------

void Guide::models(Pen & p, const Show & s) {
    constexpr float kRow = 60;
    const Look &    c = p.c;
    const auto &    choices = flow_.world.choices;
    const float     card_h = 8 + static_cast<float>(choices.size()) * (kRow + .5f) - .5f, all = 68 + 2 * kGap + card_h + 32, top = (s.h - all) / 2;
    const Rect      list{ (s.w - kCardWidth) / 2, top + 68 + kGap, kCardWidth, card_h };
    // A long list makes the page smaller.
    const auto      fits = p.pose({ .scale = std::min((s.h - 140) / all, 1.f) }, { s.middle(), s.h / 2 });
    {
        const auto group = p.pose(s.rise(0));
        heading(p, s, top, "Choose a speech model", "Cex found speech models already on this computer.", 43);
    }
    // What a row says about its model: how the picked one is doing, or where the others are.
    const auto where = [&](const Choice & o) -> std::string {
        if (flow_.picked() && &o == &flow_.chosen()) {
            if (flow_.model_failed()) return "Couldn't prepare this model";
            if (flow_.model_here()) return flow_.world.engine == World::Engine::ready ? "Ready" : "Checking…";
            return std::format("Downloading… {}", percent());
        }
        if (o.id.empty()) return "On this computer · not tested by Cex";
        return o.path.empty() ? std::format("{} MB download", (o.bytes + 500'000) / 1'000'000) : "On this computer";
    };
    {
        const auto group = p.pose(s.rise(1));
        card(p, list);
        for (size_t i = 0; i < choices.size(); ++i) {
            const Choice &  o = choices[i];
            const Rect      r{ list.x + 4, list.y + 4 + static_cast<float>(i) * (kRow + .5f), list.w - 8, kRow };
            const ui::Touch t = p.touch(r, { .label = o.name, .value = &o == &flow_.chosen() ? "on" : "off", .role = "radio" });
            if (i) separator(p, list, r.y);
            if (t.hover || t.press) p.fill(r, c.line_on(c.base, c.dark ? .059f : .039f), 6);
            p.radio({ r.x + 12, r.y + 13.5f }, &o == &flow_.chosen());
            p.text({ r.x + 36, r.y + 11 }, o.name, type::ui, c.text, Align::left, r.w - 48);
            p.say({ r.x + 36, r.y + 37 }, where(o), type::small, c.muted);
            if (i == 0) p.badge({ r.right() - 12, r.y + 22 }, "Recommended");
            if (t.clicked) return flow_.pick(o);
        }
    }
    const auto group = p.pose(s.arrive(s.now), { s.middle(), list.bottom() + 38 });
    if (button_row(p, { s.middle(), list.bottom() + kGap + 2 }, { { "Continue", { Kind::contrast, 15 } } }) == 0) flow_.next();
}

// --- The permissions --------------------------------------------------------------------------------------------

void Guide::permissions(Pen & p, const Show & s) {
    constexpr std::string_view kAllowed = "Allowed";
    const Look & c      = p.c;
    const bool   access = s.page == Page::accessibility;
    struct Row {
        Permission                    permission;
        std::string                   text;
        std::string_view              button;  // Empty: it is allowed.
        bool                          fix = false, loud = false;
        std::vector<std::string_view> lines = {};
        float                         h = 0;
    };
    std::vector<Row> rows;
    if (!access || flow_.world.microphone != Access::granted) {
        const bool denied = flow_.world.microphone == Access::denied;
        rows.push_back({ .permission = Permission::microphone,
                         .text = denied ? "Switch on Cex in System Settings" : "macOS shows the mic in use while Cex keeps it ready. You can turn that off in Settings.",
                         .button = flow_.world.microphone == Access::granted ? "" : denied ? "Open System Settings" : "Allow", .loud = true });
    }
    if (access) {
        const bool given = flow_.world.accessibility == Access::granted, asked = flow_.accessibility_asked(), stale = flow_.accessibility_stale();
        rows.push_back({ .permission = Permission::accessibility,
                         .text = given || !asked ? "Notices the shortcut and pastes your words"
                                 : stale         ? "An older Cex entry can keep this off"
                                 : flow_.world.control.plus ? "Click +, choose Cex, then Override System Protections"
                                                            : "Switch on Cex in System Settings",
                         .button = given ? "" : !asked ? "Allow" : stale ? "Still grey? Fix it" : "Open", .fix = asked && stale, .loud = !asked && rows.empty() });
    }
    const auto look = [](const Row & r) { return ButtonLook{ r.loud ? Kind::contrast : Kind::neutral }; };
    float      all  = static_cast<float>(rows.size() - 1) * .5f;
    for (Row & r : rows) {
        r.lines = wrap(r.text, type::small, kCardWidth - 72 - (r.button.empty() ? 33 + width(kAllowed, type::strong) : width(r.button, look(r))));
        all += r.h = std::max(38 + static_cast<float>(r.lines.size()) * type::small.line, 58.f);
    }
    const float top = (s.h - (62 + kGap + all)) / 2;
    const Rect  list{ (s.w - kCardWidth) / 2, top + 62 + kGap, kCardWidth, all };
    {
        const auto group = p.pose(s.rise(0));
        heading(p, s, top, access ? "Make it work everywhere" : "Let Cex hear you", access ? "Let Cex notice your shortcut and type your words in any app." : "Cex listens only while you hold your shortcut.");
    }
    // After the grant, the card rests while the user reads the check mark. Then it dips a little and flies away.
    const float since = flow_.page() == s.page ? flow_.since_grant() : kNever, u = clamp01((since - Flow::kGrantRests) / Flow::kFloatsOff);
    Pose        pose = s.rise(1);
    if (u > 0 && s.still) pose = { .alpha = 1 - u };
    if (u > 0 && !s.still) {
        const float dip = u < .16f ? std::sin(kPi * u / .16f) : 0, f = std::max(u - .16f, 0.f) / .84f;
        pose = { .scale = 1 + .025f * dip - .14f * f, .dy = 5 * dip - 460 * f * f - 40 * f, .alpha = 1 - smooth((f - .25f) / .75f) };
    }
    const auto group = p.pose(pose, list.center());
    card(p, list);
    for (float y = list.y; const Row & r : rows) {
        const float middle = y + r.h / 2, text = middle - (22 + static_cast<float>(r.lines.size()) * type::small.line) / 2;
        if (y > list.y) separator(p, list, y);
        p.icon(r.permission == Permission::microphone ? Icon::microphone : Icon::cursor, { list.x + 16, middle - 8 }, 16, c.icon);
        p.say({ list.x + 44, text }, r.permission == Permission::microphone ? "Microphone" : flow_.world.control.name, type::strong, c.text);
        for (float line = text + 22; const std::string_view words : r.lines) p.say({ list.x + 44, line }, words, type::small, c.muted), line += type::small.line;
        if (r.button.empty()) {
            const float x     = list.right() - 22 - width(kAllowed, type::strong);
            const auto  comes = p.pose(s.arrive(since), { x + 10, middle });
            p.icon(Icon::check, { x - 21, middle - 8 }, 16, c.ok);
            p.say({ x, middle - 10 }, kAllowed, type::strong, c.ok);
        } else if (const auto id = p.ui.scope(static_cast<uint64_t>(r.permission)); p.button({ list.right() - 16 - width(r.button, look(r)), middle - 14 }, r.button, look(r), c.base)) {
            return r.fix ? flow_.allow_again() : flow_.allow(r.permission);
        }
        y += r.h + .5f;
    }
}

// --- "Cex is ready" ---------------------------------------------------------------------------------------------

void Guide::ready(Pen & p, const Show & s) {
    constexpr std::string_view kHome = "Lives quietly in your menu bar";
    constexpr float            kLogo = 64, kLogoBox = 88, kLogin = 68;
    const Look &               c   = p.c;
    const float                top = (s.h - (284 + kLogin)) / 2, copy = top + kLogoBox + 24;
    {
        // The logo grows out of the meter of the download.
        const Point middle{ s.middle(), top + kLogoBox / 2 };
        Pose        pose = s.rise(0);
        if (s.from && !s.still) {
            const Point meter{ s.from->x + 17, s.from->y + 15 };
            const float u = spring(s.now, .42f);
            pose = { .scale = std::lerp(16 / kLogo, 1.f, u), .dx = (meter.x - middle.x) * (1 - u), .dy = (meter.y - middle.y) * (1 - u) };
        }
        const auto group = p.pose(pose, middle);
        p.logo(middle, kLogo, s.still ? 1 : s.now);
    }
    {
        const auto group = p.pose(s.rise(1));
        p.title({ s.middle(), copy - .5f }, "Cex is ready", Align::center);
        p.keys_line({ s.middle(), copy + 56 }, verb(), labels(), "anywhere, then talk.");
    }
    const float home_w = 58.5f + width(kHome, type::small);
    const Rect  home{ s.middle() - home_w / 2, copy + 94, home_w, 30 };
    {
        const auto group = p.pose(s.rise(2));
        p.lift(home, 15, Lift::raised, c.page);
        p.box(home, 15, c.raised, c.line);
        if (flow_.world.grail) p.fill(ui::grail_glyph({ home.x + 10, home.y + 6 }), c.text);
        else p.meter({ home.x + 12, home.y + 8 }, 14, 1);
        p.fill({ home.x + 36, home.y + 9, .5f, 12 }, c.line_on(c.raised, .063f));
        p.say({ home.x + 46.5f, home.y + 9 }, kHome, type::small, c.muted);
    }
    login(p, s, home.bottom() + 20);
    const float next  = home.bottom() + 20 + kLogin;
    const auto  group = p.pose(s.arrive(s.now), { s.middle(), next + 14 });
    const int   pressed = button_row(p, { s.middle(), next }, { { "Try again", {} }, { "Start using Cex", { Kind::contrast } } });
    if (pressed == 0) flow_.try_again();
    if (pressed == 1) flow_.leave(false);
}

void Guide::login(Pen & p, const Show & s, float y) {
    const Look &           c     = p.c;
    const bool             on    = flow_.world.starts_at_login;
    const float            since = flow_.since_login();
    const std::string_view question = on ? "Cex opens when your Mac starts." : "Open Cex when your Mac starts?", label = on ? "Launches at login" : "Launch at login";
    const ButtonLook       look{ .icon = on ? Icon::check : Icon::none };
    const float            question_w = width(question, type::body), button_w = width(label, look);
    const float            x = s.middle() - (question_w + 12 + button_w) / 2;
    const Rect             button{ x + question_w + 12, y, button_w, 28 };
    const auto             group = p.pose(s.arrive(s.now), { s.middle(), y + 24 });
    p.say({ x, y + 3.5f }, question, type::body, on ? c.muted : c.text);
    if (on && !s.still && since < Flow::kLoginBurst) {
        // Sixteen short rays fly off the button.
        const Color colors[]{ c.ember, c.hue(Tint::yuzu).pure, c.hue(Tint::mint).pure, c.hue(Tint::cobalt).pure, c.hue(Tint::lilac).pure };
        const float left = 1 - since / Flow::kLoginBurst;
        for (int n = 0; n < 16; ++n) {
            const float angle = static_cast<float>(n) / 16 * kTurn + .27f * static_cast<float>(n % 3), far = 18 + 7 * static_cast<float>(n % 4), tip = far * (1 - std::exp(-7 * since));
            const float tail = std::max(tip - std::max(far * .5f * left, 1.f), 0.f), dx = std::cos(angle), dy = std::sin(angle);
            const Point from{ button.center().x + 82 * dx, button.center().y + 20 * dy + 24 * since * since };
            p.line({ from.x + dx * tail, from.y + dy * tail }, { from.x + dx * tip, from.y + dy * tip }, fade(colors[n % 5], left), 2);
        }
    }
    {
        const float u    = clamp01(since / .45f);
        const auto  pops = p.pose({ .scale = on && !s.still ? 1 + .12f * std::sin(kPi * u) * (1 - u) : 1 }, button.center());
        if (p.button({ button.x, button.y }, label, look)) return flow_.toggle_login();
    }
    std::string how(verb());
    how[0] = static_cast<char>(how[0] + 32);
    p.say({ s.middle(), y + 36 }, on ? "It'll be there before your coffee is." : std::format("It's tiny. It naps in your menu bar until you {} the key.", how), type::small, c.faint, Align::center);
}

}  // namespace cex::guide
