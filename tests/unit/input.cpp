#include "base/cf.hpp"
#include "base/text.hpp"
#include "check.hpp"
#include "input/shortcuts.hpp"

#include <Carbon/Carbon.h>
#include <ranges>

namespace cex {

TEST("the text of a binding") {
    for (const char * s : { "option-auto", "fn-tap", "cmd-shift", "right-option-2x", "both-options", "custom:tap:opt+shift+V", "custom:2x:lctrl+bshift+cmd+fn+Key200", "custom:F5", "custom:auto:lopt" }) {
        const auto b = Binding::parse(s);
        CHECK(b);
        if (b) CHECK_EQ(b->text(), s);
    }
    for (const char * s : { "", "option-xx", "custom:", "custom:A", "custom:zz:opt", "custom:opt+??" }) CHECK(!Binding::parse(s));
    CHECK_EQ(Binding::dictation().text(), "option-auto");
    CHECK_EQ(Binding::paste_last().keys(), "⌥ ⇧ V");
    CHECK_EQ(Binding::dictation().label(), "Hold / 2x ⌥ to dictate");
    CHECK(CancelKey::parse("none")->text() == "none" && CancelKey::parse("Escape")->text() == "esc" && CancelKey::parse("custom:F5")->text() == "custom:F5" && !CancelKey::parse("option"));
}
TEST("the held keys") {
    const Binding b = Binding::dictation();
    CHECK(b.matches(mod::left_opt) && b.matches(mod::opt) && !b.matches(mod::opt | mod::fn) && !b.matches(0));
}
TEST("the shortcut recorder") {
    using K = KeyEvent::Kind;
    ShortcutRecorder r;
    r.begin(Press::hold);
    CHECK(!r.step({ .kind = K::modifiers, .mods = mod::right_opt }));
    auto d = r.step({ .kind = K::modifiers });
    CHECK(d && d->binding.text() == "right-option" && !r.active());
    r.begin(Press::tap);
    CHECK(!r.step({ .kind = K::down, .key = 0 }));  // A letter needs a modifier.
    d = r.step({ .kind = K::down, .key = 96, .mods = mod::fn });
    CHECK(d && d->binding.text() == "custom:tap:F5");
}

// Reads a layout of macOS. This does not change the layout of the user.
KeyLayout layout(const char * name) {
    const auto data = [](const char * id) -> std::vector<uint8_t> {
        const auto text = CFStringCreateWithCString(nullptr, std::format("com.apple.keylayout.{}", id).c_str(), kCFStringEncodingUTF8);
        const void * keys[] = { kTISPropertyInputSourceID }, * values[] = { text };
        const auto filter = CFDictionaryCreate(nullptr, keys, values, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
        const auto list   = TISCreateInputSourceList(filter, true);
        const Defer free([&] { CFRelease(text), CFRelease(filter), list ? CFRelease(list) : void(); });
        CHECK(list && CFArrayGetCount(list) == 1);
        const auto uchr = CFDataRef(TISGetInputSourceProperty(TISInputSourceRef(CFArrayGetValueAtIndex(list, 0)), kTISPropertyUnicodeKeyLayoutData));
        return { CFDataGetBytePtr(uchr), CFDataGetBytePtr(uchr) + CFDataGetLength(uchr) };
    };
    return KeyLayout::from(data(name), data("US"));
}

TEST("the letters of other keyboard layouts") {
    constexpr KeyCode dot = 47, w = 13, q = 12, four = 21, e = 14;
    const auto        us = layout("US"), dvorak = layout("Dvorak"), half = layout("DVORAK-QWERTYCMD"), french = layout("French"), russian = layout("Russian");
    for (KeyCode k = 0; k < 256; ++k) CHECK(us.letter(k, 0) == k && us.letter(k, mod::cmd) == k && KeyLayout().letter(k, 0) == k);
    CHECK(dvorak.letter(dot, mod::opt) == key::v && dvorak.key_for(key::v) == dot && dvorak.letter(key::escape, 0) == key::escape);
    // This layout is Dvorak, but the shortcuts with ⌘ are on the US keys.
    CHECK(half.letter(dot, mod::opt) == key::v && half.letter(key::v, mod::left_cmd) == key::v && half.key_for(key::v) == key::v);
    // A and Q change their places, and the digits need ⇧.
    CHECK(french.letter(q, 0) == key::a && french.key_for(key::a) == q && french.letter(four, mod::cmd | mod::shift) == four && french.letter(6, 0) == w);
    // Cyrillic letters use the US keys.
    CHECK(russian.letter(key::v, 0) == key::v && russian.letter(e, mod::cmd) == e && russian.key_for(key::v) == key::v);
    // The digits of the keypad are other keys.
    CHECK(us.letter(83, 0) == 83 && us.letter(10, 0) == 10);
}

// A script for the tests of the shortcuts. An event is `TIME` in ms and then:
//   =lopt+lshift         the held modifiers are now these     =0  none
//   +C -C *C             a key goes down, goes up, repeats
//   .down .drag .click   the mouse
// Another word after the dot changes the state of the dictation. The result is the script with the actions after `>`.
using K = KeyEvent::Kind;

constexpr struct {
    std::string_view name;
    Mods             mod;
    CGEventFlags     flags;
} kMods[] = { { "lcmd", mod::left_cmd, kCGEventFlagMaskCommand | 0x08 },    { "rcmd", mod::right_cmd, kCGEventFlagMaskCommand | 0x10 },
              { "lopt", mod::left_opt, kCGEventFlagMaskAlternate | 0x20 },  { "ropt", mod::right_opt, kCGEventFlagMaskAlternate | 0x40 },
              { "lctrl", mod::left_ctrl, kCGEventFlagMaskControl | 0x01 },  { "rctrl", mod::right_ctrl, kCGEventFlagMaskControl | 0x2000 },
              { "lshift", mod::left_shift, kCGEventFlagMaskShift | 0x02 },  { "rshift", mod::right_shift, kCGEventFlagMaskShift | 0x04 },
              { "fn", mod::fn, kCGEventFlagMaskSecondaryFn } };

struct Token {
    std::string_view        text, word;  // `word` is not empty for a token that is not a key and not the mouse.
    std::optional<KeyEvent> event;
};
Token parse(std::string_view text, Mods & held) {
    const auto at   = text.find_first_of("=+-*.");
    const auto what = text.substr(at + 1);
    KeyEvent   e{ .time = Clock::time_point(std::chrono::milliseconds(*parse_number<int>(text.substr(0, at)))) };
    if (text[at] == '=') {
        held = 0;
        for (const auto name : split(what, '+'))
            for (const auto & m : kMods) held |= m.name == name ? m.mod : 0;
    } else if (text[at] == '.') {
        if (what != "down" && what != "drag" && what != "click") return { text, what, {} };
        e.kind = what == "drag" ? K::pointer_drag : what == "click" ? K::pointer_click : K::pointer_down;
    } else {
        e.kind   = text[at] == '-' ? K::up : K::down;
        e.repeat = text[at] == '*';
        e.key    = what == "Esc" ? key::escape : *key_from_name(what);
    }
    e.mods = held | (e.key == key::home || e.key == key::end ? mod::fn : 0);  // macOS adds it.
    return { text, {}, e };
}
// Calls `step` for each token of a script and adds its answer.
std::string play(std::string_view script, const Fn<std::string(const Token &)> & step) {
    Mods                     held = 0;
    std::vector<std::string> out;
    for (const auto word : split_words(script)) {
        const Token t      = parse(word.substr(0, word.find('>')), held);
        const auto  answer = step(t);
        out.push_back(std::format("{}{}{}", t.text, answer.empty() ? "" : ">", answer));
    }
    return join(out, " ");
}
// "option-auto custom:End"
std::vector<Binding> bindings(std::string_view text) {
    return split_words(text) | std::views::transform([](std::string_view word) { return *Binding::parse(word); }) | std::ranges::to<std::vector>();
}
// Follows the dictation as the app does. `.lock`: the HUD makes the recording hands-free. `.take`: another shortcut takes the held keys.
// `.tail` and `.work`: the recording that stopped is in this phase.
std::string play(std::string_view keys, std::string_view script, EscapeRule escape = {}, Take now = {}) {
    using A = Matcher::Action;
    Matchers m(bindings(keys), escape);
    Mods held = 0;
    return play(script, [&](const Token & t) -> std::string {
        if (t.word == "lock") now.hands_free = true;
        if (t.word == "take") m.interrupt(held);
        if (t.word == "tail") now.phase = Take::Phase::tail;
        if (t.word == "work") now.phase = Take::Phase::finishing;
        if (!t.event) return {};
        held           = t.event->mods;
        const A action = m.step(*t.event, now);
        if (action == A::start || action == A::start_hands_free)
            now = { .phase = Take::Phase::listening, .hands_free = action == A::start_hands_free, .resumed = now.phase == Take::Phase::tail };
        if (action == A::stop || action == A::cancel) now = {};
        if (action == A::keep) now.hands_free = true;
        constexpr const char * kNames[] = { "", "start", "free", "stop", "cancel", "ask", "keep" };
        return kNames[size_t(action)];
    });
}

TEST("holds, taps, and other shortcuts with the same modifiers") {
    static constexpr struct {
        const char * binding;
        const char * script;
    } kCases[] = {
        // A hold. Only the correct side counts, and the chord breaker does not end it.
        { "right-option", "0=lopt 10=ropt>start 12+Key68 1200.down 1500=0>stop" },
        { "custom:lopt", "10=ropt 20=lctrl+ropt 30=0 100=lopt>start 500=0>stop" },
        // Another key makes it another shortcut. The modifiers start again only after the user releases all of them.
        { "right-option", "600=ropt>start 620+C>cancel 640=ropt+lshift 660=ropt 700=0 800=ropt>start" },
        { "right-option", "0=ropt>start 5000+C>cancel 5100=0" },
        { "custom:auto:opt", "100=lopt>start 180=lopt+lcmd>cancel 200=lopt+lcmd+lshift 220=lcmd+lshift 300=0 500=lopt>start" },
        { "custom:auto:opt", "100=lopt>start 1300=lopt+lshift>stop 1400=0" },
        // The mouse. After 1 s, clicks and drags do not mean another shortcut.
        { "cmd-shift", "100=lcmd+lshift>start 300.down 350.click>cancel 500=0" },
        { "cmd-shift", "100=lcmd+lshift>start 250.drag>cancel 400=0" },
        { "cmd-shift", "100=lcmd+lshift>start 1600.click 1700.drag 2000=0>stop" },
        { "cmd-shift", "100=lcmd+lshift>start 300=lcmd+lshift+lopt>cancel 400=0" },
        // Hold or double tap. A short press cancels, and the second one within 320 ms stays.
        { "option-auto", "100=lopt>start 180=0>cancel 300=ropt>free 360=0 900=lopt>stop 960=0" },
        { "option-auto", "100=lopt>start 180=0>cancel 501=lopt>start 800=0>stop" },
        { "option-auto", "100=lopt>start 150=0>cancel 250=lopt>free 320=lopt+lshift>cancel 400=0" },
        { "option-auto", "100=lopt>start 180+C>cancel 200=0 300=lopt>start" },
        // Tap and double tap wait for the release.
        { "option-tap", "100=lopt 160=0>free 600=lopt 660=0>stop" },
        { "option-tap", "100=lopt 120+C 140-C 160=0 200=lopt 260=0>free 300=lopt 320+C 400=0" },
        { "option-2x", "100=lopt 160=0 280=lopt 340=0>free 900=lopt>stop 960=0" },
        { "option-2x", "100=lopt 160=0 280=lopt 481=0 700=lopt 760=0>free" },
        { "option-2x", "100=lopt 110+C 130=0 180=lopt 210=0" },
        // fn. The 🌐 key sends its own event, which spoils only other modifiers.
        { "fn", "100=fn>start 110+Key179 500=0>stop" },
        { "option-auto", "100=lopt>start 110+Key179>cancel 500=0" },
        { "fn-tap", "10+Right 100=fn 120+Right 160=0 400=fn 460=0>free 900=fn 960=0>stop" },
        { "fn-2x", "100=fn 160=0 280=fn 340=0>free 900=fn>stop 960=0" },
        { "fn-auto", "100=fn>start 400=0>stop 600=fn>start 640+Right>cancel 680=0 1000=fn>start 1080=0>cancel 1220=fn>free 1280=0 2000=fn>stop" },
        // A key with modifiers. Repeats do nothing, and the modifiers can go up first.
        { "custom:ctrl+Space", "0=lctrl 10+Space>start 300*Space 400-Space>stop 500=0" },
        { "custom:ctrl+Space", "0=lctrl 10+Space>start 400=0>stop 410-Space" },
        { "custom:ctrl+Space", "0=lctrl 5+C 6-C 10+Space>start 20.click 30.drag 40+C 400-Space>stop" },
        { "custom:tap:ctrl+Space", "0=lctrl 10+Space>free 20-Space 310*Space 500+Space>stop 510-Space" },
        { "custom:2x:ctrl+Space", "0=lctrl 10+Space 20-Space 200+Space>free 210-Space 900+Space>stop 910-Space" },
        { "custom:auto:ctrl+Space", "0=lctrl 100+Space>start 160-Space>cancel 200+Space>free 210=0 220-Space 900=lctrl 910+Space>stop 1400-Space" },
        // Keys that always carry fn.
        { "custom:F13", "0=fn+lcmd 10+F13 15-F13 20=fn 25+F13>start 400-F13>stop" },
        { "custom:tap:Mic", "0=fn+lshift 10+Mic 15-Mic 20=fn 25+Mic>free 30-Mic 40+Mic>stop" },
        { "custom:fn+F13", "0+F13 10-F13 20=fn 30+F13>start 400-F13>stop" },
        { "custom:cmd+Space", "0=lcmd+fn 10+Space 15-Space 20=lcmd 25+Space>start" },
        // The HUD makes a hold hands-free. The next press ends it.
        { "cmd-shift", "10=lcmd+lshift>start 20.lock 30=0 900=lcmd+lshift>stop 960=0" },
        { "custom:ctrl+Space", "0=lctrl 10+Space>start 15.lock 20=0 21-Space 30=lctrl 31+Space>stop" },
        // Return in a long hold is a new line, and not the end of the words. In a short one, it is a shortcut of the app.
        { "option-auto", "100=lopt>start 900+Return 910-Return 1500=0>stop" },
        { "option-auto", "100=lopt>start 200+Return>cancel 210-Return 300=0" },
        // Another shortcut takes the held keys, also when ⇧ came first.
        { "option-auto", "100=lshift 120=lopt+lshift 140.take 200=lopt 220=0 400=lopt>start" },
        // A second press in the tail. If it is only a touch or another shortcut, the words before it stay.
        { "option-auto", "100=lopt>start 900=0>stop 910.tail 1000=lopt>start 1800=0>stop" },
        { "option-auto", "100=lopt>start 900=0>stop 910.tail 920=lopt>start 940=0>stop 950.tail 960=lopt>start 1100=0>stop" },
        { "option-auto", "100=lopt>start 900=0>stop 910.tail 1000=lopt>start 1080+C>stop 1200=0" },
        { "right-option", "100=ropt>start 900=0>stop 910.tail 1000=ropt>start 1050=ropt+lshift>stop 1200=0" },
        { "custom:auto:ctrl+Space", "0=lctrl 100+Space>start 900-Space>stop 910.tail 950+Space>start 1000-Space>stop" },
        { "option-auto", "100=lopt>start 180=0>cancel 300=ropt>free 360=0 900=lopt>stop 910.tail 960=0 1000=lopt>start 2000=0>stop" },
        { "option-tap", "100=lopt 160=0>free 600=lopt 660=0>stop 670.tail 700=lopt 750=0" },
        { "custom:tap:ctrl+Space", "0=lctrl 10+Space>free 20-Space 500+Space>stop 505.tail 510-Space 540+Space 550-Space" },
        // A press during the work of the model begins the next recording.
        { "option-auto", "100=lopt>start 900=0>stop 910.work 1000=lopt>start 1800=0>stop" },
        { "option-auto", "100=lopt>start 900=0>stop 910.work 1000=lopt>start 1080=0>cancel 1200=lopt>free" },
        { "option-auto", "100=lopt>start 900=0>stop 910.work 1000=lopt>start 1080+C>cancel 1200=0" },
        { "option-tap", "100=lopt 160=0>free 600=lopt 660=0>stop 670.work 900=lopt 950=0>free" },
        { "option-2x", "100=lopt 160=0 280=lopt 340=0>free 900=lopt>stop 910.work 960=0 1200=lopt 1250=0 1400=lopt 1450=0>free" },
    };
    for (const auto & c : kCases) CHECK_EQ(play(c.binding, c.script), c.script);
}

TEST("more than one shortcut for the dictation") {
    static constexpr struct {
        const char * bindings;
        const char * script;
    } kCases[] = {
        // Only the shortcut that started the dictation ends it. The keys of the others do nothing.
        { "fn custom:auto:End right-option", "100=fn>start 200+End 250*End 260-End 500=0>stop" },
        { "fn custom:auto:End right-option", "100+End>start 200=fn 250=0 300=ropt 350=0 500-End>stop 600=ropt>start 900=0>stop" },
        { "fn custom:auto:End right-option", "100+End>start 160-End>cancel 250+End>free 300-End 500=fn 550=0 1000+End>stop 1060-End" },
        { "fn custom:auto:End right-option", "100+End>start 500+Esc>cancel 550-End 600=ropt>start 700+C>cancel 750=0 800=fn>start" },
        { "custom:ctrl+Space custom:ctrl+opt", "0=lctrl 10+Space>start 200=lctrl+lopt 300=lctrl 500-Space>stop" },
        // A tap counts only if no other dictation came after it.
        { "fn custom:auto:End", "100+End>start 160-End>cancel 180=fn>start 200=0>stop 250+End>start" },
        // A longer shortcut takes over the recording of a hold, and the first modifiers end nothing after that.
        { "option-auto custom:tap:opt+Space", "100=lopt>start 150+Space>keep 190-Space 210=0 600=lopt 640+Space>stop 680-Space 700=0" },
        { "option-auto custom:opt+Space", "100=lopt>start 150+Space 500-Space>stop 550=0 600=lopt>start" },
        { "option-auto custom:opt+cmd", "100=lopt>start 150=lopt+lcmd 500=lopt>stop 550=0" },
        { "cmd-shift custom:tap:cmd+shift+D", "100=lcmd+lshift>start 150+D>keep 190-D 220=0" },
        { "custom:tap:opt+Space option-auto", "100=lopt>start 150+Space>keep 190-Space 220=0" },
        { "fn custom:fn+F13", "100=fn>start 200+F13 500-F13>stop 550=0" },
        // With two taps, the first one is not a dictation.
        { "option-auto custom:2x:opt+Space", "100=lopt>start 140+Space>cancel 180-Space 250+Space>free 290-Space 310=0" },
        { "option-auto custom:2x:opt+Space", "100=lopt>start 140+Space>cancel 170-Space 190=0 220=lopt>start 260+Space>keep" },
        { "option-auto custom:auto:opt+Space", "100=lopt>start 140+Space 200-Space>cancel 250+Space>free 290-Space 310=0" },
        { "option-auto custom:tap:opt+cmd", "100=lopt>start 150=lopt+lcmd>cancel 200=lopt>free 250=0 400=lopt+lcmd 450=0>stop" },
        // Not after the second tap or the button of the HUD, and not on the left key if the shortcut has the right one.
        { "option-auto custom:tap:opt+Space", "100=lopt>start 150=0>cancel 220=lopt>free 260+Space 300-Space 320=0" },
        { "option-auto custom:tap:opt+Space", "100=lopt>start 150.lock 200+Space 250-Space 300=0 900=lopt>stop" },
        { "option-auto custom:tap:ropt+Space", "100=lopt>start 150+Space>cancel 200-Space 250=0" },
        // After the release, each shortcut can go on.
        { "fn custom:auto:End", "100=fn>start 900=0>stop 910.tail 950+End>start 1500=fn 1550=0 1600-End>stop" },
        { "fn custom:auto:End", "100=fn>start 900=0>stop 910.work 950+End>start 1500-End>stop" },
        { "option-auto custom:2x:opt+Space", "100=lopt>start 900=0>stop 910.tail 940=lopt>start 960+Space>stop" },
    };
    for (const auto & c : kCases) CHECK_EQ(play(c.bindings, c.script), c.script);

    // A change of the settings in the middle of a dictation.
    Matchers m(bindings("fn custom:End custom:F13"));
    CHECK(m.step({ .kind = K::down, .key = 105 }, {}) == Matcher::Action::start && m.owner().binding().text() == "custom:F13");
    m.set(bindings("fn custom:tap:F13"), {});
    CHECK_EQ(m.owner().binding().text(), "custom:tap:F13");
    m.set(bindings("fn custom:End"), {});
    CHECK_EQ(m.owner().binding().text(), "fn");
}
TEST("two shortcuts for the same keys") {
    const auto conflict = [](const char * a, const char * b) { return Binding::parse(a)->conflicts(*Binding::parse(b)) && Binding::parse(b)->conflicts(*Binding::parse(a)); };
    CHECK(conflict("option", "custom:2x:lopt") && conflict("both-options", "right-option-tap") && conflict("custom:End", "custom:tap:End") && conflict("custom:opt+shift+V", "custom:tap:ropt+shift+V"));
    CHECK(!conflict("right-option", "custom:lopt") && !conflict("option", "custom:opt+cmd") && !conflict("option", "custom:opt+Space") && !conflict("fn", "custom:End") && !conflict("custom:F13", "custom:fn+F13"));
}

TEST("Escape") {
    static constexpr struct {
        const char * binding;
        EscapeRule   escape;
        const char * script;
    } kCases[] = {
        // Not in the first 300 ms of a hold, not as a repeat, and not with a modifier that is not a part of the shortcut.
        { "cmd-shift", {}, "1000=lcmd+lshift>start 1100+Esc 1299+Esc 1300+Esc>cancel 1400=0" },
        { "cmd-shift", {}, "1000=lcmd+lshift>start 1350*Esc 1360+Esc>cancel" },
        { "option-2x", {}, "10=lopt 20=0 30=lopt 40=0>free 45=lcmd 50+Esc 55=0 60+Esc>cancel" },
        { "option-tap", {}, "10=lopt 20=0>free 30=lopt 40+Esc>cancel 50=0" },
        // In each phase, and immediately.
        { "cmd-shift", { .any_phase = true }, "1000=lcmd+lshift>start 1100+Esc>cancel" },
        // Another key cancels, so Escape goes to the app. It spoils a tap, but not a hold.
        { "cmd-shift", { .cancels = false }, "1000=lcmd+lshift>start 1500+Esc 1700=0>stop" },
        { "option-auto", { .cancels = false }, "1000=lopt>start 1500+Esc 1700=0>stop" },
        { "option-tap", { .cancels = false, .any_phase = true }, "10=lopt 20=0>free 30=lopt 40+Esc 45-Esc 50=0 60=lopt 70=0>stop" },
        { "option-2x", { .cancels = false }, "10=lopt 20=0 30=lopt 40=0>free 50+Esc 60=lopt>stop" },
        // After the release, and for all words of a recording that went on.
        { "option-auto", {}, "100=lopt>start 900=0>stop 910.work 1000+Esc" },
        { "option-auto", { .any_phase = true }, "100=lopt>start 900=0>stop 910.work 1000+Esc>cancel" },
        { "option-auto", {}, "100=lopt>start 900=0>stop 910.tail 1000=lopt>start 1400+Esc>cancel" },
    };
    for (const auto & c : kCases) CHECK_EQ(play(c.binding, c.script, c.escape), c.script);

    // The event tap keeps Escape from the other apps only when it cancels.
    using P = Take::Phase;
    const Matcher idle(Binding::dictation()), any(Binding::dictation(), { .any_phase = true }), never(Binding::dictation(), { .cancels = false, .any_phase = true });
    const auto    cancels = [](const Matcher & m, P phase) { return m.escape_from({ phase }) == Clock::time_point(); };
    CHECK(!cancels(idle, P::idle) && cancels(idle, P::listening) && !cancels(idle, P::tail) && !cancels(idle, P::finishing));
    CHECK(!cancels(any, P::idle) && cancels(any, P::tail) && cancels(any, P::finishing) && !cancels(never, P::listening));
    // After the stop, no key can lose the text. A cancel is only for the next recording.
    for (const char * script : { "10=lopt>start 20+C>stop 30+Esc 40=0", "10+Esc 20=lopt>start 100=0>stop" }) CHECK_EQ(play("option-auto", script, {}, { P::tail, true }), script);
    for (const char * script : { "10=lopt>start 20+C>cancel 30+Esc 40=0", "10+Esc 20=lopt>start 100=0>cancel" }) CHECK_EQ(play("option-auto", script, {}, { P::finishing, true }), script);
}

// --- The event tap without a tap ------------------------------------------------------------------------------

// A system event that nobody posts.
Cf<CGEventRef> system_event(const KeyEvent & e, bool caps = false) {
    Cf<CGEventRef> out;
    if (e.kind >= K::pointer_down) {
        constexpr CGEventType kTypes[2][3] = { { kCGEventLeftMouseDown, kCGEventLeftMouseDragged, kCGEventLeftMouseUp }, { kCGEventOtherMouseDown, kCGEventOtherMouseDragged, kCGEventOtherMouseUp } };
        const CGPoint         at{ e.kind == K::pointer_drag ? 30.0 : 10.0, 10 };
        out.reset(CGEventCreateMouseEvent(nullptr, kTypes[e.key == 2][int(e.kind) - int(K::pointer_down)], at, CGMouseButton(e.key)));
    } else {
        out.reset(CGEventCreateKeyboardEvent(nullptr, e.key, e.kind == K::down));
        if (e.kind == K::modifiers) CGEventSetType(out.get(), kCGEventFlagsChanged);
        CGEventSetIntegerValueField(out.get(), kCGKeyboardEventAutorepeat, e.repeat);
    }
    CGEventFlags flags = caps ? kCGEventFlagMaskAlphaShift : 0;
    for (const auto & m : kMods) flags |= e.mods & m.mod ? m.flags : 0;
    CGEventSetFlags(out.get(), flags);
    return out;
}
KeyReader::Answer read(KeyReader & r, const KeyEvent & e, bool caps = false) {
    const auto event = system_event(e, caps);
    return r.read(CGEventGetType(event.get()), event.get(), e.time);
}

TEST("the event tap wakes the app only for its shortcuts and keeps their keys") {
    KeyReader r;
    r.can_take         = true;
    r.filter.shortcuts = { Binding::dictation(), Binding::paste_last() };
    const auto sent    = [&](const KeyEvent & e) { const auto a = read(r, e); r.unseen = 0; return std::pair(a.event.has_value(), a.taken); };
    using P            = std::pair<bool, bool>;
    constexpr Mods both = mod::left_opt | mod::left_shift;
    // Typing and the mouse do not wake the app.
    for (const auto kind : { K::down, K::up, K::pointer_down, K::pointer_click }) CHECK(sent({ .kind = kind, .key = kind < K::pointer_down ? key::c : KeyCode(0) }) == P(false, false));
    CHECK(sent({ .kind = K::modifiers, .mods = mod::left_cmd }) == P(false, false) && sent({ .kind = K::modifiers, .mods = mod::left_opt }) == P(true, false));
    CHECK(r.activity == 1);
    // The key of the shortcut goes only to this app, until it goes up, and it is not a key that the user typed.
    CHECK(sent({ .kind = K::down, .key = key::v, .mods = both }) == P(true, true));
    CHECK(sent({ .kind = K::down, .key = key::v, .mods = both, .repeat = true }) == P(false, true) && sent({ .kind = K::up, .key = key::v }) == P(false, true));
    CHECK(sent({ .kind = K::up, .key = key::v }) == P(false, false) && r.activity == 1);
    CHECK(sent({ .kind = K::down, .key = key::v, .mods = both | mod::left_cmd }) == P(false, false) && r.activity == 2);
    // Escape alone, and only from the time when it cancels.
    r.filter.escape_from = Clock::time_point(5ms);
    CHECK(sent({ .kind = K::down, .key = key::escape, .time = Clock::time_point(4ms) }) == P(false, false));
    CHECK(sent({ .kind = K::down, .key = key::escape, .mods = mod::left_opt, .time = Clock::time_point(6ms) }) == P(false, false));
    CHECK(sent({ .kind = K::down, .key = key::escape, .time = Clock::time_point(6ms) }) == P(true, true));
    // Without the accessibility permission, the tap can only listen.
    r.can_take = false;
    CHECK(sent({ .kind = K::down, .key = key::v, .mods = both }) == P(true, false));
}
TEST("no event gets lost while the main thread sets a new filter") {
    KeyReader r;
    r.filter.shortcuts = { Binding::dictation() };
    CHECK(read(r, { .mods = mod::left_opt }).event && r.unseen == 1);
    CHECK(read(r, { .kind = K::down, .key = key::c, .mods = mod::left_opt }).event && r.unseen == 2);
    r.unseen = 0;
    CHECK(!read(r, { .kind = K::up, .key = key::c, .mods = mod::left_opt }).event);
}
TEST("our own events, the mouse, and Caps Lock in the event tap") {
    KeyReader r;
    r.can_take   = true;
    r.filter.all = true;
    // The other apps get our ⌘V, but not the chord breaker.
    for (const KeyCode code : { key::v, key::chord_breaker }) {
        const auto e = system_event({ .kind = K::down, .key = code });
        CGEventSetIntegerValueField(e.get(), kCGEventSourceUserData, kOwnEvent);
        const auto a = r.read(kCGEventKeyDown, e.get(), {});
        CHECK(!a.event && a.taken == (code == key::chord_breaker));
    }
    CHECK(r.activity == 0 && r.unseen == 0);
    // A press is a click or a drag, not both. One without its start is nothing.
    const auto kind = [&](K k, KeyCode button = 0) { const auto a = read(r, { .kind = k, .key = button }); return a.event ? std::optional(a.event->kind) : std::nullopt; };
    CHECK(!kind(K::pointer_click) && kind(K::pointer_down) == K::pointer_down && kind(K::pointer_click) == K::pointer_click);
    CHECK(kind(K::pointer_down) && kind(K::pointer_drag) == K::pointer_drag && !kind(K::pointer_drag) && !kind(K::pointer_click));
    r.filter = { .middle_button = true }, r.unseen = 0;
    CHECK(!kind(K::pointer_down) && kind(K::pointer_down, 2) && kind(K::pointer_click, 2) == K::pointer_click);
    // Caps Lock is a key only if it starts a dictation.
    const auto caps = [&](bool on) { return read(r, { .key = key::caps_lock }, on).event; };
    r.unseen = 0;
    CHECK(!caps(true) && !caps(false));
    r.filter.caps_lock = true;
    const auto on = caps(true), off = caps(false);
    CHECK(on && on->kind == K::down && on->key == key::caps_lock && off && off->kind == K::up);
}
TEST("the event tap after a time without events") {
    KeyReader r;
    r.can_take         = true;
    r.filter.shortcuts = { *Binding::parse("custom:ctrl+Space") };
    CHECK(read(r, { .kind = K::down, .key = key::space, .mods = mod::left_ctrl }).taken);
    read(r, { .kind = K::down, .key = key::c, .mods = mod::left_ctrl });
    const auto missed = r.catch_up(0, [](KeyCode k) { return k == key::c; }, {});
    CHECK(missed.size() == 2 && missed[0].kind == K::up && missed[0].key == key::space && missed[1].kind == K::modifiers && missed[1].mods == 0);
    CHECK(!read(r, { .kind = K::up, .key = key::space }).taken);
}

// --- All shortcuts --------------------------------------------------------------------------------------------

TEST("the keys that complete a shortcut") {
    KeyReader r;
    r.filter.shortcuts = { Binding::dictation(), Binding::paste_last(), *Binding::parse("custom:tap:ropt+shift+4"), *Binding::parse("custom:tap:F5"), *Binding::parse("custom:tap:fn+opt+C") };
    using Keys         = std::vector<Hotkeys::Key>;
    CHECK(r.next_keys(mod::left_opt | mod::left_shift) == Keys{ { 9, key::v } });
    CHECK(r.next_keys(mod::right_opt | mod::left_shift) == Keys{ { 9, key::v }, { 21, 21 } });  // The side of the modifier counts.
    CHECK(r.next_keys(0).empty() && r.next_keys(mod::left_opt).empty() && r.next_keys(mod::left_opt | mod::fn).empty());
    r.layout = layout("Dvorak");
    CHECK(r.next_keys(mod::left_opt | mod::left_shift) == Keys{ { 47, key::v } });
}
TEST("a hotkey of macOS") {
    std::vector<KeyEvent> got;
    Hotkeys               hotkeys([&](const KeyEvent & e) { got.push_back(e); });
    // The events of macOS, but only for this process.
    const auto send = [](UInt32 kind, OSType owner, UInt32 id) {
        EventRef            event = nullptr;
        const EventHotKeyID key{ owner, id };
        CreateEvent(nullptr, kEventClassKeyboard, kind, 0, kEventAttributeNone, &event);
        SetEventParameter(event, kEventParamDirectObject, typeEventHotKeyID, sizeof key, &key);
        const OSStatus done = SendEventToEventTarget(event, GetApplicationEventTarget());
        ReleaseEvent(event);
        return done == noErr;
    };
    CHECK(!send(kEventHotKeyPressed, 'CexK', key::v) && got.empty());  // No key yet.
    const Mods         held   = mod::left_ctrl | mod::left_opt | mod::left_shift | mod::left_cmd;
    const Hotkeys::Key keys[] = { { 90, key::v } };  // F20, so the user does not lose a key during this test.
    hotkeys.set(keys, held);
    CHECK(send(kEventHotKeyPressed, 'CexK', key::v) && send(kEventHotKeyReleased, 'CexK', key::v) && !send(kEventHotKeyPressed, 'Hex!', key::v));
    CHECK(got.size() == 2 && got[0].kind == KeyEvent::Kind::down && got[1].kind == KeyEvent::Kind::up);
    for (const auto & e : got) CHECK(e.key == key::v && e.mods == held && Clock::now() - e.time < 1s);
}

struct FakeKeys : KeySource {
    KeyReader                  reader;
    Fn<void(const KeyEvent &)> on_event;
    int                        broken = 0;
    bool                       up = true, caps_works = true;

    FakeKeys() { reader.can_take = true; }
    Access   start(Fn<void(const KeyEvent &)> f) override { return on_event = std::move(f), Access::full; }
    void     set_filter(const KeyFilter & f) override { reader.filter = f; }
    uint64_t activity() const override { return reader.activity; }
    bool     all_keys_up() const override { return up; }
    void     break_chord(Mods) override { ++broken; }
    bool     switch_caps_lock_off() override { return reader.caps_on &= !caps_works, caps_works; }
    // Goes the same way as a real event. Returns true if the other apps do not get it.
    bool press(const KeyEvent & e, bool caps = false) {
        const auto a = read(reader, e, caps);
        if (a.event) on_event(*a.event), --reader.unseen;
        return a.taken;
    }
};
struct FakeDictation final : DictationControl {
    Take        now;
    std::string log;
    Fn<void()>  elsewhere;

    void note(std::string_view what) { log += std::format("{}{}", log.empty() ? "" : ",", what); }
    void become(Take t) { now = t, take_changed(); }
    Take take() const override { return now; }
    void start(bool hands_free, Time) override {
        const bool tail = now.phase == Take::Phase::tail;
        note(hands_free ? "free" : "start"), become({ .phase = Take::Phase::listening, .hands_free = hands_free, .resumed = tail, .heard = tail && now.heard });
    }
    void stop(Time) override {
        if (now.listening()) note("stop"), become({ .phase = Take::Phase::tail, .hands_free = now.hands_free, .resumed = now.resumed, .heard = now.heard });
    }
    void cancel() override {
        if (now.active()) note("cancel");
        become({});
    }
    void ask_to_cancel() override { note("ask"), now.asks = false, take_changed(); }
    void keep_recording() override { note("keep"), become({ .phase = Take::Phase::listening, .hands_free = true }); }
    void typed() override {
        if (now.return_waits) note("typed"), become({});
    }
    void clicked(Fn<void()> f) override { note("clicked"), elsewhere = std::move(f); }
};
struct Bench {
    FakeKeys                       keys;
    FakeDictation                  dictation;
    Shortcuts                      shortcuts{ keys, dictation };
    bool                           annotating = false;
    std::optional<Binding>         paste = Binding::paste_last(), area = Binding::parse("custom:cmd+shift+4"), annotate = Binding::parse("custom:opt+shift+S");
    std::array<Subscription, 3>    added{
        shortcuts.add({ .keys = [&] { return paste; }, .tapped = [&] { dictation.note("paste"); }, .held = [&] { dictation.note("picker"); } }),
        shortcuts.add({ .keys = [&] { return area; }, .pressed = [&] { dictation.note("area"); }, .during_dictation = true }),
        shortcuts.add({ .keys = [&] { return annotate; }, .pressed = [&] { dictation.note("annotate"); }, .released = [&] { dictation.note("up"); }, .in_use = [&] { return annotating; } }),
    };
    explicit Bench(const Shortcuts::Config & config = {}) {
        shortcuts.start();
        shortcuts.configure(config);
    }
    // `.done`: the text is in the app. `!` marks a key that the other apps do not get.
    std::string play(std::string_view script) {
        return cex::play(script, [&](const Token & t) {
            using P = Take::Phase;
            Take now = dictation.now;
            if (t.word == "done") now = {};
            if (t.word == "text") now.phase = P::finishing;
            if (t.word == "heard") now.heard = true;
            if (t.word == "lock") now.hands_free = true;
            if (t.word == "long") now.asks = true;
            if (t.word == "waits") now = { .return_waits = true };
            if (!t.word.empty()) dictation.become(now);
            const bool taken = t.event && keys.press(*t.event);
            return (taken ? "!" : "") + std::exchange(dictation.log, {});
        });
    }
};

TEST("other shortcuts and the dictation") {
    static constexpr struct {
        const char * dictation;
        const char * script;
    } kCases[] = {
        // Paste last: a tap pastes, also if a modifier goes up first. Another key, a click, or one more modifier prevents it.
        { "option-auto", "0=lshift 1=lshift+lopt 10+V>! 110-V>!paste 120=0" },
        { "option-auto", "0=lshift 1=lshift+lopt 10+V>! 90=lopt>paste 100-V>! 110=0 120=lopt>start 500=0>stop" },
        { "option-auto", "0=lshift 1=lshift+lopt 10+V>! 100*V>! 210-V>!picker 220=0" },
        { "option-auto", "0=lshift 1=lshift+lopt 10+V>! 50+C 60-C 100-V>! 110=0" },
        { "option-auto", "0=lshift 1=lshift+lopt 10+V>! 50.down 100-V>! 110=0" },
        { "option-auto", "0=lshift 1=lshift+lopt 10+V>! 50=lshift+lopt+lcmd 100-V>! 110=0" },
        // ⌥ starts a dictation, and ⇧V makes it another shortcut: at once, after the second tap, and after more than 1 s.
        { "option-auto", "100=lopt>start 180=lopt+lshift>cancel 200+V>! 250-V>!paste 260=lopt 270=0 400=lopt>start" },
        { "option-auto", "100=lopt>start 150=0>cancel 250=lopt>free 320=lopt+lshift>cancel 330+V>! 350-V>!paste 360=0" },
        { "option-auto", "100=lopt>start 200.heard 1300=lopt+lshift>stop 1310+V>!cancel 1350-V>!paste 1360=0" },
        { "option-auto", "100=lopt>start 1300=lopt+lshift>stop 1305.text 1310+V>!cancel 1350-V>!paste 1360=0" },
        // But not after the user said something, and not during a hands-free recording.
        { "option-auto", "100=lopt>start 200.heard 1300=lopt+lshift>stop 1305.text 1310+V>! 1350-V>! 1360=0" },
        { "cmd-shift", "100=lcmd+lshift>start 200.lock 210=0 300=lopt 310=lopt+lshift 320+V>! 330-V>! 340+S>! 350=0" },
        { "option-auto", "100=lopt>start 180=lopt+lshift>cancel 200+S>!annotate 250-S>!up 260=0" },
        // A picture of the screen is possible at each time. It ends only a hold with the same modifiers.
        { "cmd-shift", "10=lcmd+lshift>start 20+4>!cancel,area 25-4>! 30=0 40=lcmd+lshift>start" },
        { "cmd-shift-tap", "5=lcmd 6=0 10=lcmd+lshift 20+4>!area 25-4>! 30=0 100=lcmd+lshift 160=0>free 200=lcmd+lshift 210+4>!area 220-4>! 230=0" },
        { "option-auto", "100=lopt>start 1300=0>stop 1310=lcmd 1320=lcmd+lshift 1350+4>!area 1360-4>! 1370.text 1380+4>!area" },
        { "option-auto", "100=lopt>start 150.lock 160=0 200=lcmd+lshift 210+4>!area 220-4>! 230=0 300=lopt>stop" },
        { "option-auto", "100=lopt>start 180=lopt+lcmd>cancel 200=lopt+lcmd+lshift 220=lcmd+lshift 230+4>!area 240-4>! 300=0 500=lopt>start" },
        // Not a longer shortcut of another app.
        { "option-auto", "0=lcmd+lshift+lopt 10+4 20-4 30+V 40-V" },
        // The key of the dictation belongs to this app in each phase.
        { "custom:tap:Mic", "0=fn 10+Mic>!free 20-Mic>! 500+Mic>!stop 510-Mic>! 515+Mic>! 516-Mic>! 520.text 530+Mic>!free 540-Mic>!" },
        // While a Return waits, each key and each click prevents it. Escape does only that.
        { "option-auto", "0.waits 10+Esc>!typed 20-Esc>! 30+Esc" },
        { "option-auto", "0.waits 10+C>typed" },
        { "option-auto", "0.waits 10.down>typed" },
        // Each shortcut of the dictation has the same rules. Its keys never go to the other apps.
        { "custom:tap:Mic option-auto", "100=lopt>start 180=lopt+lshift>cancel 200+V>! 250-V>!paste 260=lopt 270=0 400=lopt>start" },
        { "option-auto cmd-shift", "10=lcmd+lshift>start 20+4>!cancel,area 25-4>! 30=0 40=lcmd+lshift>start" },
        { "option-auto cmd-shift", "10=lopt>start 1300=0>stop 1310=lcmd 1320=lcmd+lshift>start 1350+4>!stop,area 1360-4>! 1370=0 1380.done 1400=lopt>start" },
        { "option-auto", "10=lopt>start 1300=0>stop 1310=lopt>start 1320=lopt+lshift>stop 1350+V>! 1360-V>!paste 1370=0" },
        { "fn-tap custom:auto:End", "0+End>!start 300*End>! 400-End>!stop 410.done 420=fn 430=0>free 440+End>! 450-End>! 500=fn 510=0>stop" },
        { "option-auto custom:tap:opt+Space", "100=lopt>start 150+Space>!keep 190-Space>! 210=0 600+Esc>!cancel" },
        // Escape during a recording.
        { "option-auto", "100=lopt>start 200+Esc 210-Esc 1000+Esc>cancel 1300=0" },
        { "option-2x", "100=lopt 150=0 200=lopt 250=0>free 260+Esc>!cancel 270-Esc>! 280+Esc" },
        // A long recording asks first. It goes on, and it needs no second press if the user goes on too.
        { "option-2x", "100=lopt 150=0 200=lopt 250=0>free 6000.long 6010+Esc>!ask 6020-Esc>! 6500+Esc>!cancel" },
        { "option-auto", "100=lopt>start 6000.long 6010+Esc>ask 6020-Esc 6500+Esc>cancel 6600=0" },
        { "option-auto", "100=lopt>start 6000.long 6010+Esc>ask 6020-Esc 6500=0>stop" },
    };
    for (const auto & c : kCases) {
        Bench b({ .dictation = bindings(c.dictation) });
        CHECK_EQ(b.play(c.script), c.script);
        CHECK(!b.keys.reader.unseen);
    }
}
TEST("a dictation without a key belongs to the main shortcut") {
    Bench b({ .dictation = bindings("fn custom:tap:End") });
    CHECK_EQ(b.play("100+End>!free 110-End>! 200+End>!stop 210-End>! 220.done"), "100+End>!free 110-End>! 200+End>!stop 210-End>! 220.done");
    b.dictation.start(true, {});
    b.dictation.log.clear();
    CHECK_EQ(b.shortcuts.dictation_keys().text(), "fn");
    CHECK_EQ(b.play("300+End>! 310-End>! 400=fn>stop"), "300+End>! 310-End>! 400=fn>stop");
}
TEST("a custom key cancels, and Escape goes to the app") {
    Bench b({ .cancel = *CancelKey::parse("custom:F5"), .cancel_any_phase = true });
    CHECK_EQ(b.play("0+F5 5-F5 100=lopt>start 400+Esc 410-Esc 1000=0>stop 1010.text 1020+F5>!cancel 1030-F5>! 1040+F5"),
             "0+F5 5-F5 100=lopt>start 400+Esc 410-Esc 1000=0>stop 1010.text 1020+F5>!cancel 1030-F5>! 1040+F5");
    constexpr auto kLong = "2000=lopt>start 2100.lock 2200=0 8000.long 8010+F5>!ask 8020-F5>! 8500+F5>!cancel";
    CHECK_EQ(b.play(kLong), kLong);
}
TEST("the chord breaker follows a hold of ⌥ alone") {
    const auto broken = [](const char * keys, const char * script) {
        Bench b({ .dictation = bindings(keys) });
        b.play(script);
        return b.keys.broken;
    };
    CHECK(broken("option-auto", "0=lopt") == 1 && broken("cmd-shift", "0=lcmd+lshift") == 0 && broken("option-tap", "0=lopt 10=0") == 0);
}
TEST("a long press of another shortcut") {
    Bench b;
    b.play("0=lshift 1=lshift+lopt 10+V");
    CHECK(run_until([&] { return b.dictation.log == "picker"; }, 1));
    CHECK_EQ(b.play("300-V 310=0"), "300-V>!picker 310=0");  // `picker` is from before.
}
TEST("a click during a recording") {
    // The dictation finds out if the click selected a text field. If not, it was a ⌥-click for the app.
    for (const bool field : { true, false }) {
        Bench b;
        b.play("100=lopt 200.down");
        CHECK_EQ(b.play("250.click"), "250.click>clicked");
        if (!field) b.dictation.elsewhere();
        CHECK_EQ(b.dictation.log, field ? "" : "cancel");
        CHECK(b.dictation.now.active() == field);
    }
    // The answer comes too late if the user talks, released the key, or pressed it again. Later clicks need no answer.
    for (const char * then : { "260.heard", "260=0", "260=0 300=lopt" }) {
        Bench b;
        b.play("100=lopt 200.down 250.click");
        auto elsewhere = std::move(b.dictation.elsewhere);
        b.play(then);
        elsewhere();
        CHECK_EQ(b.dictation.log, "");
    }
    Bench b;
    b.play("100=lopt 2000.down 2050.click");
    CHECK(b.dictation.now.listening() && !b.dictation.elsewhere);
    // The HUD has its own buttons.
    b.shortcuts.pointer_on_hud = [] { return true; };
    CHECK_EQ(b.play("2100.down 2150.click"), "2100.down 2150.click");
}
TEST("Caps Lock and the middle mouse button") {
    Bench      b({ .caps_lock = true, .middle_button = true });
    const auto caps = [&](int ms, bool on) { return b.keys.press({ .key = key::caps_lock, .time = Clock::time_point(std::chrono::milliseconds(ms)) }, on), std::exchange(b.dictation.log, {}); };
    CHECK_EQ(caps(1000, true), "free");
    CHECK_EQ(caps(1010, true), "");    // The light is off again. The key bounces.
    CHECK_EQ(caps(1020, false), "");   // Our own change.
    CHECK_EQ(caps(2000, true), "stop");
    b.play("2010.done");
    b.play("3000=lopt");
    b.dictation.log.clear();
    CHECK_EQ(caps(3500, true), "");  // Not during a hold.
    b.play("3600=0 3610.done");
    // The light stays on, so the next press switches it off.
    std::string error;
    const auto  s = b.shortcuts.failed.connect([&](const std::string & e) { error = e; });
    b.keys.caps_works = false;
    CHECK_EQ(caps(5000, true), "free");
    CHECK_EQ(error, "Could not reset Caps Lock state");
    CHECK_EQ(caps(5400, false), "stop");
    b.play("5410.done");

    const auto middle = [&](K kind) { b.keys.press({ .kind = kind, .key = 2 }); };
    middle(K::pointer_down), middle(K::pointer_click);
    middle(K::pointer_down), middle(K::pointer_drag);
    CHECK(!run_until([&] { return !b.dictation.log.empty(); }, 0.55));
    middle(K::pointer_down);
    CHECK(run_until([&] { return b.dictation.log == "free"; }, 1));
}
TEST("a pause of the shortcuts") {
    Bench b;
    int   changes = 0;
    const auto s = b.shortcuts.changed.connect([&] { ++changes; });
    b.play("100=lopt");
    b.shortcuts.toggle_pause();
    CHECK_EQ(b.dictation.log, "cancel");
    b.dictation.log.clear();
    CHECK(b.shortcuts.paused() && changes == 1);
    // Another app gets all keys, except for the end of an annotation.
    CHECK_EQ(b.play("200=0 300=lopt 400=lopt+lshift 410+V 420-V 430=0"), "200=0 300=lopt 400=lopt+lshift 410+V 420-V 430=0");
    b.annotating = true;
    b.shortcuts.update();
    CHECK_EQ(b.play("500=lopt+lshift 510+S>!annotate 700=lshift>up 710-S>! 720=0"), "500=lopt+lshift 510+S>!annotate 700=lshift>up 710-S>! 720=0");
    // The end of the pause waits until the user holds no key.
    b.keys.up = false;
    b.shortcuts.toggle_pause();
    CHECK(!run_until([&] { return !b.shortcuts.paused(); }, 0.15));
    b.keys.up = true;
    b.play("1000=0");
    CHECK(run_until([&] { return !b.shortcuts.paused(); }, 1) && changes == 3);
    CHECK_EQ(b.play("2000=lopt>start"), "2000=lopt>start");
}
TEST("the recorder gets all keys") {
    Bench       b;
    std::string got;
    b.play("100=lopt");
    b.shortcuts.record(Press::tap, [&](ShortcutRecorder::Done d) { got = d.binding.text(); });
    CHECK_EQ(b.dictation.log, "cancel");
    b.dictation.log.clear();
    CHECK_EQ(b.play("200=lopt+lshift 210+V 220-V 230=lopt 240=0"), "200=lopt+lshift 210+V 220-V 230=lopt 240=0");
    CHECK(got == "custom:tap:opt+shift+V" && !b.shortcuts.recorder().active());
    CHECK_EQ(b.play("300=lopt>start"), "300=lopt>start");
}
TEST("macOS 27.3 has the choice between all apps and some apps") {
    bool is_new = false;
    if (__builtin_available(macOS 27.3, *)) is_new = true;
    CHECK(has_choice_of_apps() == is_new);  // `dlsym` finds the names, so the compiler cannot check them.
}
TEST("the overlay for pictures uses ⌥ itself") {
    Bench b;
    b.shortcuts.option_in_use = [] { return true; };
    CHECK_EQ(b.play("100=lopt 200=0"), "100=lopt 200=0");
}

}  // namespace cex
