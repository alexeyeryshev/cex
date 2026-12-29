#include "keyboard.hpp"

namespace cex::guide {
namespace {

// A wide key has its word in a corner.
struct Cap {
    uint8_t          key;
    float            units;
    std::string_view legend;
    Align            align = Align::center;
};
constexpr float kPitch = 31.344828f, kGap = 3.5f, kEdge = 10.5f, kHeight = 27.4f;

constexpr Cap kBeforeQ[]{ { keys::tab, 1.5f, "tab", Align::left } }, kBeforeA[]{ { keys::caps, 1.75f, "caps", Align::left } }, kBeforeZ[]{ { keys::shift, 2.25f, "shift", Align::left } };
constexpr Cap kAfterDigits[]{ { keys::erase, 1.5f, "delete", Align::right } }, kAfterA[]{ { keys::enter, 1.75f, "return", Align::right } }, kAfterZ[]{ { keys::right_shift, 2.25f, "shift", Align::right } };
constexpr Cap kBottom[]{
    { keys::fn, 1, "fn", Align::left }, { keys::control, 1, "⌃" }, { keys::option, 1, "⌥" }, { keys::command, 1.25f, "⌘" }, { keys::space, 5, "" },
    { keys::right_command, 1.25f, "⌘" }, { keys::right_option, 1, "⌥" }, { keys::left, 1, "←" }, { keys::up, 1, "▲" }, { keys::right, 1, "→" },
};
constexpr struct {
    std::span<const Cap> before;
    std::string_view     letters;
    std::span<const Cap> after;
} kRows[]{ { {}, "`1234567890-=", kAfterDigits }, { kBeforeQ, "QWERTYUIOP[]\\", {} }, { kBeforeA, "ASDFGHJKL;'", kAfterA }, { kBeforeZ, "ZXCVBNM,./", kAfterZ }, { kBottom, "", {} } };

struct Colors {
    Color page, deck, rim, well, cap, pressed, cap_rim, strong, ink, warm;
    explicit Colors(const Look & c) {
        const Color line = fade(c.dark ? ui::kWhite : ui::kBlack, .102f);
        page    = c.page;
        deck    = c.dark ? blend(c.layer1, c.layer2, .55f) : blend(c.layer2, c.line, .35f);
        rim     = c.dark ? blend(line, ui::kWhite, .05f) : line;
        well    = c.dark ? c.page : blend(c.layer2, line, .28f);
        cap     = c.dark ? blend(c.raised, c.layer2, .32f) : ui::kWhite;
        strong  = fade(line, 1.96f);
        pressed = c.dark ? blend(c.raised, strong, .55f) : blend(c.layer2, line, .6f);
        cap_rim = c.dark ? blend(c.line, ui::kWhite, .05f) : c.line;
        ink     = c.dark ? blend(c.text, ui::kWhite, .18f) : blend(c.text, c.muted, .15f);
        warm    = c.holy ? c.accent : blend(c.ember, ui::kWhite, c.dark ? .3f : .42f);
    }
};
// Lays a transparent color on a solid one.
Color lay(Color on, Color ink) { return mix(on, fade(ink, 1 / std::max(ink.a, .001f)), ink.a); }
// How much of a key the eye sees at a strength of light.
float seen(bool dark, float v) { return dark ? square(clamp01(v)) : 1 - square(1 - clamp01(v)); }
// How much a key gives way to the voice pill.
float in_pocket(Rect r) {
    const Point c = r.center();
    return 1 - smooth((std::hypot((c.x - 236) / 136, (c.y - 48) / 58) - 1) / .35f);
}

void draw_key(Pen & p, const Keyboard & k, const Colors & tone, Color well, Rect r, const Cap & cap) {
    const Look & c    = p.c;
    const float  far  = r.x / kKeyboardSize.w * .72f + r.y / kKeyboardSize.h * .28f;  // The light comes from the top left corner.
    const float  rise = smooth(k.enter * 1.32f - far * .32f), down = k.depth[cap.key], lit = k.glow[cap.key], red = cap.key == keys::enter ? k.flash : 0;
    const float  base = k.light * (1 - k.hollow * in_pocket(r)), vis = seen(c.dark, std::max(std::lerp(base, 1.f, lit), red)) * rise;
    r = r.moved(0, 2.2f * down + 1.5f * (1 - rise));
    if (red > .02f) p.cast(r, 5, { { 0, 10, .35f } }, c.danger, red * rise);
    if (lit > .02f) p.cast({ r.x - .5f, r.y + .5f, r.w + 1, r.h + 1 }, 5.5f, { { 0, 12, c.dark ? .42f : .28f } }, tone.warm, lit * rise);
    if (vis <= .003f) return;
    const bool  small  = r.h < 20;
    const float radius = small ? 3.5f : 5;
    const Color face   = blend(blend(blend(tone.cap, tone.pressed, down), tone.warm, lit * (c.dark ? .72f : .62f)), blend(c.page, c.danger, .3f), red), fill = lay(well, blend(tone.page, face, vis));
    const Color edge   = blend(blend(blend(tone.cap_rim, tone.strong, down), tone.warm, .82f * lit), c.danger, red);
    p.box(r, radius, fill, lay(fill, blend(tone.page, edge, vis)));
    p.fill({ r.x + .7f * radius, r.y + .5f, r.w - 1.4f * radius, .5f }, mix(fill, ui::kWhite, (c.dark ? .06f : .55f) * (1 - .6f * down) * vis));
    if (cap.legend.empty()) return;
    const Color ink = blend(tone.page, blend(blend(blend(tone.ink, c.strong, down), c.dark ? c.page : c.strong, .88f * lit), c.danger, red), vis);
    if (cap.align != Align::center) return p.text({ cap.align == Align::left ? r.x + 4.5f : r.right() - 4.5f, r.bottom() - 13 }, cap.legend, type::key_word, ink, cap.align);
    Type letter = lit > .2f ? type::key_lit : type::key_letter;
    letter.font.size = small ? 6.8f : cap.key < keys::enter ? 12 : 11.2f, letter.line = letter.font.size + 2;
    p.text({ r.center().x, r.center().y - letter.line / 2 }, cap.legend, letter, ink, Align::center);
}

}  // namespace

void Keyboard::draw(Pen & p, Point at) const {
    if (!p.ui.drawing()) return;
    const auto   group = p.pose({ .dx = at.x, .dy = at.y });
    const Colors tone(p.c);
    const float  vis = (.12f + .88f * seen(p.c.dark, light)) * enter;
    const Rect   deck{ 0, 0, kKeyboardSize.w, kKeyboardSize.h };
    if (p.c.dark) p.cast(deck, 15, { { 6, 18, .42f } }, ui::kBlack, vis);
    const Color back = blend(tone.page, tone.deck, vis), well = lay(back, blend(tone.page, tone.well, vis));
    p.box(deck, 15, back, lay(back, blend(tone.page, tone.rim, vis)));
    p.fill(deck.inset(7), well, 8);
    for (Point next{ kEdge, kEdge }; const auto & row : kRows) {
        const auto key = [&](const Cap & cap) {
            const Rect r{ next.x, next.y, cap.units * kPitch - kGap, kHeight };
            next.x += cap.units * kPitch;
            if (cap.key != keys::up) return draw_key(p, *this, tone, well, r, cap);
            draw_key(p, *this, tone, well, { r.x, r.y, r.w, 12.7f }, cap);
            draw_key(p, *this, tone, well, { r.x, r.y + 14.7f, r.w, 12.7f }, { keys::down, 1, "▼" });
        };
        for (const Cap & cap : row.before) key(cap);
        for (size_t i = 0; i < row.letters.size(); ++i) key({ static_cast<uint8_t>(row.letters[i]), 1, row.letters.substr(i, 1) });
        for (const Cap & cap : row.after) key(cap);
        next = { kEdge, next.y + kHeight + kGap };
    }
}

}  // namespace cex::guide
