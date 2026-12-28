// `Element` for the accessibility interface of macOS.
#include "../base/cf.hpp"
#include "screen.hpp"

#include <ApplicationServices/ApplicationServices.h>
#include <Carbon/Carbon.h>

namespace cex {
namespace {

class AxElement final : public Element {
  public:
    AxElement(Cf<AXUIElementRef> ref, std::chrono::nanoseconds each, Clock::time_point end) : ref_(std::move(ref)), each_(each), end_(end) {}

    std::optional<std::u16string> text(const char * attribute) override { return characters(copy(attribute)); }
    std::optional<std::u16string> text(int64_t from, int64_t count) override {
        if (count == 0) return u"";
        const CFRange        range{ from, count };
        const Cf<AXValueRef> value(AXValueCreate(kAXValueTypeCFRange, &range));
        return characters(ask([&](CFTypeRef * out) { return AXUIElementCopyParameterizedAttributeValue(ref_.get(), kAXStringForRangeParameterizedAttribute, value.get(), out); }));
    }
    std::optional<int64_t> length() override {
        const auto n     = copy("AXNumberOfCharacters");
        int64_t    value = 0;
        return is(n, CFNumberGetTypeID()) && CFNumberGetValue(CFNumberRef(n.get()), kCFNumberSInt64Type, &value) ? position(value) : std::nullopt;
    }
    std::optional<int64_t> caret() override {
        const auto range = copy("AXSelectedTextRange");
        CFRange    value{};
        return is(range, AXValueGetTypeID()) && AXValueGetValue(AXValueRef(range.get()), kAXValueTypeCFRange, &value) ? position(value.location) : std::nullopt;
    }
    bool can_move_caret() override {
        Boolean yes = false;
        ask([&](CFTypeRef *) { return AXUIElementIsAttributeSettable(ref_.get(), kAXSelectedTextRangeAttribute, &yes); });
        return yes;
    }
    std::unique_ptr<Element> element(const char * attribute) override {
        auto e = copy(attribute);
        if (!is(e, AXUIElementGetTypeID())) return nullptr;
        return std::make_unique<AxElement>(Cf<AXUIElementRef>(AXUIElementRef(e.release())), each_, end_);
    }

  private:
    using Answer = Cf<CFTypeRef>;

    // An answer does not count if the user starts to type a password before it arrives.
    template <class F> Answer ask(F question) {
        const auto left = std::min<std::chrono::nanoseconds>(each_, end_ - Clock::now());
        if (left < 1ms || IsSecureEventInputEnabled()) return nullptr;  // The limit 0 would mean 6 seconds.
        AXUIElementSetMessagingTimeout(ref_.get(), std::chrono::duration<float>(left).count());
        CFTypeRef     out   = nullptr;
        const AXError error = question(&out);
        Answer        answer(out);
        return error == kAXErrorSuccess && !IsSecureEventInputEnabled() ? std::move(answer) : nullptr;
    }
    Answer copy(const char * attribute) {
        const Cf<CFStringRef> name(CFStringCreateWithCString(nullptr, attribute, kCFStringEncodingASCII));
        return ask([&](CFTypeRef * out) { return AXUIElementCopyAttributeValue(ref_.get(), name.get(), out); });
    }
    static bool                   is(const Answer & a, CFTypeID type) { return a && CFGetTypeID(a.get()) == type; }
    static std::optional<int64_t> position(int64_t n) { return n >= 0 && n <= INT32_MAX ? std::optional(n) : std::nullopt; }
    static std::optional<std::u16string> characters(const Answer & a) {
        const CFStringRef s = is(a, CFURLGetTypeID()) ? CFURLGetString(CFURLRef(a.get())) : is(a, CFStringGetTypeID()) ? CFStringRef(a.get()) : nullptr;
        if (!s) return {};
        std::u16string out(CFStringGetLength(s), u'\0');
        CFStringGetCharacters(s, { 0, CFIndex(out.size()) }, reinterpret_cast<UniChar *>(out.data()));
        return out;
    }

    Cf<AXUIElementRef>       ref_;
    std::chrono::nanoseconds each_;
    Clock::time_point        end_;
};

}  // namespace

std::unique_ptr<Element> focused_element(std::chrono::nanoseconds each, std::chrono::nanoseconds all) {
    if (!AXIsProcessTrusted()) return nullptr;
    return AxElement(Cf<AXUIElementRef>(AXUIElementCreateSystemWide()), each, Clock::now() + all).element("AXFocusedUIElement");
}

}  // namespace cex
