#include "keyboard.hpp"

#include "../base/cf.hpp"
#include "../base/text.hpp"

#include <Carbon/Carbon.h>
#include <algorithm>
#include <dlfcn.h>
#include <numeric>

namespace cex {
namespace {

constexpr UInt32 kShift = shiftKey >> 8, kCommand = cmdKey >> 8;

// The letter keys. Key 10 is the extra key of European keyboards, and the keys after 50 are the same everywhere.
constexpr bool has_letter(KeyCode k) { return k <= 50 && k != 10; }
constexpr bool is_digit_key(KeyCode k) { return k >= 18 && k <= 29 && k != 24 && k != 27; }

// What a key types, if it is one ASCII character.
char typed(const UCKeyboardLayout * layout, KeyCode code, UInt32 mods) {
    for (const UInt16 action : { kUCKeyActionDisplay, kUCKeyActionDown }) {
        UInt32       dead = 0;
        UniChar      out[4]{};
        UniCharCount n = 0;
        if (UCKeyTranslate(layout, code, action, mods, LMGetKbdType(), kUCKeyTranslateNoDeadKeysMask, &dead, std::size(out), &n, out) == noErr && n == 1) return out[0] < 128 ? char(out[0]) : 0;
    }
    return 0;
}

std::optional<KeyCode> letter_of(std::span<const uint8_t> uchr, KeyCode code, UInt32 mods) {
    if (uchr.empty()) return {};
    const auto * layout = reinterpret_cast<const UCKeyboardLayout *>(uchr.data());
    char         c      = typed(layout, code, mods);
    // On a French keyboard, the digit keys type digits only with ⇧. A shortcut such as ⌘⇧4 means the digit.
    if (is_digit_key(code) && !is_digit(c)) c = typed(layout, code, mods | kShift);
    if (!c || (is_digit_key(code) && !is_digit(c))) return {};
    c = c >= 'a' && c <= 'z' ? char(c - 'a' + 'A') : c;
    return key_from_name({ &c, 1 });
}

// The option of macOS 27.3 that means all apps. An older SDK does not have these names, so `dlsym` finds them.
struct AllApps {
    CFStringRef key = named("kAXTrustedCheckOptionTargetBundleIdentifier"), value = named("kAXTrustedCheckTargetAllApplications");

    static CFStringRef named(const char * symbol) {
        const void * at = ::dlsym(RTLD_DEFAULT, symbol);
        return at ? *static_cast<const CFStringRef *>(at) : nullptr;
    }
};
const AllApps & all_apps() {
    static const AllApps names;
    return names;
}

// For `AXIsProcessTrustedWithOptions`. Without an option, macOS answers as before 27.3 and shows no question.
Cf<CFDictionaryRef> trust_options(bool question) {
    const void * const keys[]   = { all_apps().key, kAXTrustedCheckOptionPrompt };
    const void * const values[] = { all_apps().value, kCFBooleanTrue };
    const int          first = has_choice_of_apps() ? 0 : 1, last = question ? 2 : 1;
    return Cf<CFDictionaryRef>(CFDictionaryCreate(nullptr, const_cast<const void **>(keys) + first, const_cast<const void **>(values) + first, last - first,
                                                  &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks));
}

Cf<CGEventSourceRef> source() {
    // A private source, so the modifiers that the user holds do not change the event.
    return Cf<CGEventSourceRef>(can_press_keys() ? CGEventSourceCreate(kCGEventSourceStatePrivate) : nullptr);
}
bool post(KeyCode code, CGEventFlags flags, std::span<const UniChar> text = {}) {
    const auto from = source();
    if (!from) return false;
    for (const bool down : { true, false }) {
        const Cf<CGEventRef> e(CGEventCreateKeyboardEvent(from.get(), code, down));
        if (!e) return false;
        CGEventSetFlags(e.get(), flags);
        if (!text.empty()) CGEventKeyboardSetUnicodeString(e.get(), text.size(), text.data());
        CGEventSetIntegerValueField(e.get(), kCGEventSourceUserData, kOwnEvent);
        CGEventPost(kCGHIDEventTap, e.get());
    }
    return true;
}

}  // namespace

KeyLayout::KeyLayout() {
    std::iota(plain_.begin(), plain_.end(), 0);
    command_ = plain_;
}
KeyLayout KeyLayout::from(std::span<const uint8_t> uchr, std::span<const uint8_t> latin) {
    KeyLayout out;
    for (KeyCode k = 0; k < out.plain_.size(); ++k) {
        if (!has_letter(k)) continue;
        const auto find = [&](UInt32 mods) { return letter_of(uchr, k, mods).or_else([&] { return letter_of(latin, k, mods); }).value_or(k); };
        out.plain_[k]   = uint8_t(find(0));
        out.command_[k] = uint8_t(find(kCommand));
    }
    return out;
}
KeyLayout KeyLayout::current() {
    const Cf<TISInputSourceRef> now(TISCopyCurrentKeyboardLayoutInputSource()), latin(TISCopyCurrentASCIICapableKeyboardLayoutInputSource());
    const auto data = [](TISInputSourceRef s) -> std::span<const uint8_t> {
        const auto d = s ? CFDataRef(TISGetInputSourceProperty(s, kTISPropertyUnicodeKeyLayoutData)) : nullptr;
        return d ? std::span(CFDataGetBytePtr(d), size_t(CFDataGetLength(d))) : std::span<const uint8_t>();
    };
    return from(data(now.get()), data(latin.get()));
}

KeyCode KeyLayout::letter(KeyCode pressed, Mods held) const { return pressed < plain_.size() ? (held & mod::cmd ? command_ : plain_)[pressed] : pressed; }
KeyCode KeyLayout::key_for(KeyCode letter) const {
    const auto at = std::ranges::find(command_, letter);
    return at == command_.end() ? letter : KeyCode(at - command_.begin());
}

bool has_choice_of_apps() { return all_apps().key && all_apps().value; }
bool can_press_keys() {
    static const Cf<CFDictionaryRef> quiet = trust_options(false);
    return AXIsProcessTrustedWithOptions(quiet.get());
}
void ask_to_press_keys() {
    if (has_choice_of_apps()) CGRequestPostEventAccess();  // Only this puts the app under "Recently Requested" in the menu of "+".
    AXIsProcessTrustedWithOptions(trust_options(true).get());
}

bool press_key(KeyCode code, Mods held) {
    constexpr std::pair<Mods, CGEventFlags> kFlags[] = { { mod::cmd, kCGEventFlagMaskCommand },
                                                         { mod::opt, kCGEventFlagMaskAlternate },
                                                         { mod::ctrl, kCGEventFlagMaskControl },
                                                         { mod::shift, kCGEventFlagMaskShift },
                                                         { mod::fn, kCGEventFlagMaskSecondaryFn } };
    CGEventFlags flags = 0;
    for (const auto & [mods, flag] : kFlags) flags |= held & mods ? flag : 0;
    return post(code, flags);
}
bool type_text(std::string_view text) {
    std::vector<UniChar> units;
    for (size_t i = 0; i < text.size();) {
        const char32_t c = next_char(text, i);
        if (c > 0xffff) units.append_range(std::array{ UniChar(0xd7c0 + (c >> 10)), UniChar(0xdc00 | (c & 0x3ff)) });
        else units.push_back(UniChar(c));
    }
    return post(0, 0, units);
}

}  // namespace cex
