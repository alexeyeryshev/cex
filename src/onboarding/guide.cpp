#include "guide.hpp"

namespace cex::guide {

void Guide::view(ui::Ui & ui) {
    if (ui.handling()) {
        keys(ui);
    } else if (!ui.drawing()) {
        step(ui);
    }
    if (!flow_.active()) return;

    const Look & c = look(ui.theme().dark);
    ui.canvas().fill(ui.bounds(), c.page);
    // A small window shows the guide smaller.
    const float scale = std::min({ 1.f, ui.size().w / kPageSize.w, ui.size().h / kPageSize.h });
    Pen         p(ui, pictures_, c, flow_.still);
    const auto  all = p.pose({ .scale = scale });

    const Page page = flow_.page(), last = flow_.last_page();
    Show       now{ .page = page, .now = flow_.now(), .w = ui.size().w / scale, .h = ui.size().h / scale, .still = flow_.still };
    const bool up = has_corner_pill(page), was_up = has_corner_pill(last), changes = up != was_up && now.now < 1.2f && !flow_.still;
    Show       before = now;
    before.page = last, before.now = flow_.last_now();
    const bool shown = was_up || last == Page::setup || last == Page::waiting, flies = changes && shown && (up || page == Page::waiting || page == Page::ready);
    if (flies) before.flown = true, now.from = download_rect(before);

    if (flow_.leaving()) {
        const float u    = spring(now.now, .26f);
        const auto  away = p.pose({ .dy = flow_.still ? 0 : -8 * u, .alpha = 1 - u });
        p.live = false;
        draw(p, before, last_pill_);
        p.live = true;
    }
    draw(p, now, pill_);

    // A note that two pages share stays where it is.
    const Note  text = note(page), last_text = last == page ? Note::none : note(last);
    const float turned = spring(now.now, .3f);
    if (flow_.leaving() && text != last_text) foot(p, now, last_text, 1 - turned);
    foot(p, now, text, text == last_text ? 1 : turned);
    if (up) {
        const Rect rest = corner_rect(now);
        // The width of the pill is there before its place.
        const float u = now.from ? spring(now.now, .42f) : 1, wide = now.from ? spring(now.now, .3276f) : 1;
        const Rect  from = now.from.value_or(rest);
        const auto  comes = p.pose(now.from || was_up ? Pose{} : now.arrive(now.now), { now.middle(), 24 });
        corner_pill(p, { std::lerp(from.x, rest.x, wide), std::lerp(from.y, rest.y, u), std::lerp(from.w, rest.w, wide), std::lerp(from.h, rest.h, u) });
    }
    chrome(p, now);
    if (ui.drawing()) pictures_.end_frame();
}

void Guide::step(ui::Ui & ui) {
    flow_.step(ui.time());
    const Page  page = flow_.page();
    const float now  = flow_.now();
    if (now < opened_ || page != seen_) last_pill_ = std::exchange(pill_, Pill{}), pill_time_ = 0, strikes_.clear();
    seen_ = page, opened_ = now;

    // The pill plays along with the page. It stands still when a download stops.
    const bool setup = page == Page::setup || page == Page::waiting;
    if (setup && !flow_.downloading()) pill_time_ = now;
    const float voice   = page == Page::practice && volume ? loudness_.step(volume(), now - pill_time_) : 0;
    const auto  mode_at = [&](float t) -> std::pair<hud::Mode, float> {
        if (setup) return { hud::Mode::processing, 0 };
        if (page == Page::practice) return { flow_.practice->holding() ? hud::Mode::listening : flow_.practice->works(t) ? hud::Mode::processing : hud::Mode::hidden, voice };
        if (page != Page::demo) return { hud::Mode::hidden, 0 };
        const float held = t - flow_.play->take;
        if (t < flow_.play->voice || held >= Play::kHeld + .14f) return { hud::Mode::hidden, 0 };
        if (held >= Play::kHeld) return { hud::Mode::processing, 0 };
        if (held < 0) return { hud::Mode::listening, .05f };
        const float syllables = std::abs(std::sin(9.2f * held) * std::sin(3.7f * held + .7f)) * (.65f + .35f * std::abs(std::sin(2.1f * held)));
        return { hud::Mode::listening, .5f * hud::demo_voice(held) + .5f * std::min(1.45f * (.1f + .58f * syllables), 1.f) };
    };
    bool lives = false;
    while (pill_time_ < now) {
        const float dt = std::min(now - pill_time_, 1 / 60.f);
        const auto [mode, level] = mode_at(pill_time_);
        if (mode != hud::Mode::hidden || pill_.up) lives = pill_.scope.step(dt, mode, level);
        if (lives != pill_.up) pill_.up = lives, pill_.turned = pill_time_;
        pill_time_ += std::max(dt, 1e-4f);
    }

    if (flow_.moves() || lives) return ui.frame_after({});
    // Nothing moves now, but accessibility can stay off for too long.
    if (page == Page::accessibility && flow_.accessibility_asked() && !flow_.accessibility_stale() && flow_.world.in_front) ui.frame_after(std::chrono::milliseconds(500));
}

void Guide::keys(ui::Ui & ui) {
    const Page       page = flow_.page();
    Practice * const game = page == Page::practice ? &*flow_.practice : nullptr;
    if (game && !game->playing() && ui.event().kind == ui::Event::Kind::scroll) return game->scroll(-ui.event().scroll.y, scroll_room()), ui.take_event(), ui.redraw();
    if (ui.key(key::escape)) {
        if (page == Page::demo) return flow_.next();
        const bool busy = game && (game->phase() == Practice::Phase::listening || game->phase() == Practice::Phase::transcribing);
        return busy ? void() : flow_.leave(true);
    }
    if (ui.key(key::enter)) {
        if (page == Page::models || page == Page::ready) flow_.next();
        if (game && game->typing()) game->send(flow_.now());
        return;
    }
    if (!game) return;
    if (ui.key(key::backspace)) return game->rub_out(flow_.now());
    if (const std::string text = ui.typed(); !text.empty()) game->type_in(text, flow_.now());
}

void Guide::draw(Pen & p, const Show & s, const Pill & pill) {
    const auto id = p.ui.scope(static_cast<uint64_t>(s.page));
    switch (s.page) {
        case Page::setup:
        case Page::waiting: return setup(p, s, pill);
        case Page::models: return models(p, s);
        case Page::demo: return demo(p, s, pill);
        case Page::microphone:
        case Page::accessibility: return permissions(p, s);
        case Page::sketch: return sketch(p, s);
        case Page::practice: return practice(p, s, pill);
        case Page::ready: return ready(p, s);
    }
}

// --- What the pages share ---------------------------------------------------------------------------------------

int button_row(Pen & p, Point middle, std::initializer_list<std::pair<std::string_view, ButtonLook>> buttons, ui::Here here) {
    constexpr float kGap = 10;
    float           x    = middle.x + kGap / 2;
    int             pressed = -1, i = 0;
    for (const auto & [label, look] : buttons) x -= (width(label, look) + kGap) / 2;
    for (const auto & [label, look] : buttons) {
        if (p.button({ x, middle.y }, label, look, {}, here)) pressed = i;
        x += width(label, look) + kGap;
        ++i;
    }
    return pressed;
}

void Guide::heading(Pen & p, const Show & s, float y, std::string_view title, std::string_view lead, float lead_y) {
    p.say({ s.middle(), y - .5f }, title, p.c.title, p.c.text, Align::center);
    p.say({ s.middle(), y + lead_y }, lead, type::lead, p.c.muted, Align::center);
}

bool Guide::has_corner_pill(Page page) const { return !flow_.had_model() && page != Page::setup && page != Page::models && page != Page::waiting && page != Page::ready; }
Rect Guide::corner_rect(const Show & s) const {
    const float w = 52 + width(language(), type::small_strong) + (flow_.model_here() ? 18 + width("Ready", type::small_strong) : 28);
    return { (s.w - w) / 2, 9, w, 30 };
}
void Guide::corner_pill(Pen & p, Rect r) {
    const float y = r.center().y, x = r.x + 41 + width(language(), type::small_strong);
    p.lift(r, r.h / 2, Lift::raised, p.c.page);
    p.box(r, r.h / 2, p.c.raised, p.c.line);
    p.meter({ r.x + 9, y - 8 }, 16, fraction());
    p.say({ r.x + 33, y - 6 }, language(), type::small_strong, p.c.text);
    if (flow_.model_here()) {
        p.icon(Icon::check, { x, y - 7 }, 14, p.c.ok);
        p.say({ x + 18, y - 6 }, "Ready", type::small_strong, p.c.ok);
    } else {
        p.say({ x + 28, y - 6 }, percent(), type::small_digits, p.c.muted, Align::right);
    }
}

Guide::Note Guide::note(Page page) const {
    if (flow_.model_failed()) return Note::none;
    if (page == Page::setup || page == Page::models || page == Page::microphone) return Note::privacy;
    return page == Page::practice || page == Page::ready ? Note::microphone : Note::none;
}
void Guide::foot(Pen & p, const Show & s, Note note, float alpha) {
    if (note == Note::none || alpha <= 0) return;
    const auto             group = p.pose({ .alpha = alpha });
    const bool             microphone = note == Note::microphone;
    const std::string_view line = microphone ? "macOS shows the mic as on because Cex keeps it warm, so dictation starts instantly." : "Cex hears you on this computer. Your voice never leaves it.";
    const float            y = s.h - 58, x = s.middle() - (19 + width(line, type::meta)) / 2;
    p.icon(microphone ? Icon::microphone : Icon::lock, { x, y + 2.5f }, 13, p.c.muted);
    p.say({ x + 19, y }, line, type::meta, p.c.muted);
    if (!microphone) return;
    const std::string how = flow_.world.shortcut.holds() ? "while you hold" : verb() == "Tap" ? "after you tap" : "after you double-tap";
    p.say({ s.middle(), y + type::meta.line }, std::format("It only records {} {}.", how, join(labels(), "")), type::meta, p.c.muted, Align::center);
}

bool Guide::leads_back(Page page) const { return flow_.listed() && (page == Page::demo || page == Page::microphone || page == Page::waiting || page == Page::sketch); }
float Guide::skip_since(const Show & s) const { return s.now - (flow_.had_model() && flow_.granted() ? 0 : flow_.play->typing + 2); }
void Guide::chrome(Pen & p, const Show & s) {
    constexpr float      kTop = 8;
    constexpr ButtonLook kSkip{ Kind::quiet };
    if (leads_back(s.page)) {
        // At the right of the round buttons of the window.
        const auto comes = p.pose(leads_back(flow_.last_page()) ? Pose{} : s.arrive(s.now), { 110, kTop + 14 });
        if (p.button({ 91, kTop }, "Back", { Kind::plain })) return flow_.back();
    }
    // On the demo, this button fades out while the page shows its own.
    const float alpha = s.page == Page::demo ? 1 - spring(skip_since(s), .6f) : s.page == Page::practice && !flow_.practice->scored(s.now) ? 1 : 0;
    if (alpha <= .004f) return;
    const auto fades = p.pose({ .alpha = alpha });
    p.live           = alpha == 1;
    if (p.button({ s.w - 20 - width("Skip", kSkip), kTop }, "Skip", kSkip)) flow_.skip();
    p.live = true;
}

Layer Guide::start_pill(const Pen & p, const Pill & pill, Point middle, float size, float alpha) {
    hud::Pose pose = pill.scope.pose();
    pose.alpha *= alpha;
    if (!p.ui.drawing() || pose.alpha <= .004f) return {};
    const Size  box{ 200 * size, 80 * size };
    hud::Sketch s = Painter::sketch(p.c, box);
    hud::draw_waveform(s, pill.scope, pose, { box.w / 2, box.h / 2 + pose.dy * size }, { .size = size });
    return painter.start(p, { middle.x - box.w / 2, middle.y - box.h / 2, box.w, box.h }, std::move(s), false);
}

// --- Words ------------------------------------------------------------------------------------------------------

float Guide::fraction() const {
    const Download * const d = flow_.downloading();
    return flow_.model_here() ? 1 : d && d->total ? static_cast<float>(static_cast<double>(d->done) / static_cast<double>(d->total)) : 0;
}
std::string Guide::percent() const { return std::format("{}%", static_cast<int>(100 * fraction() + .5f)); }
std::string Guide::amount() const {
    const Download * const d     = flow_.downloading();
    const uint64_t         total = d && d->total ? d->total : flow_.chosen().bytes, done = d ? std::min(d->done, total) : 0;
    return std::format("{} of {} MB", (done + 500'000) / 1'000'000, (total + 500'000) / 1'000'000);
}
std::string_view Guide::verb() const {
    const Press press = flow_.world.shortcut.press;
    return press == Press::tap ? "Tap" : press == Press::double_tap ? "Double-tap" : "Hold";
}
std::vector<Guide::Cap> Guide::caps() const {
    const Binding &  b = flow_.world.shortcut;
    std::vector<Cap> out;
    const auto add = [&out](Side side, std::string_view glyph, uint8_t left, uint8_t right) {
        if (side == Side::any) out.push_back({ std::string(glyph), left });
        if (side == Side::left || side == Side::both) out.push_back({ std::format("Left {}", glyph), left });
        if (side == Side::right || side == Side::both) out.push_back({ std::format("Right {}", glyph), right });
    };
    if (b.fn) out.push_back({ "Fn", keys::fn });
    add(b.ctrl, "⌃", keys::control, keys::control);
    add(b.opt, "⌥", keys::option, keys::right_option);
    add(b.shift, "⇧", keys::shift, keys::right_shift);
    add(b.cmd, "⌘", keys::command, keys::right_command);
    if (b == Binding{ .shift = Side::any, .cmd = Side::any, .press = b.press }) std::swap(out[0], out[1]);
    if (b.key) {
        const std::string label = key_label(*b.key);
        out.push_back({ label, label == "Space" ? keys::space : label.size() == 1 ? static_cast<uint8_t>(label[0]) : uint8_t{ 0 } });
    }
    if (out.empty()) out.push_back({ "⌥" });
    return out;
}
std::vector<std::string> Guide::labels() const {
    std::vector<std::string> out;
    for (Cap & cap : caps()) out.push_back(std::move(cap.label));
    return out;
}

}  // namespace cex::guide
