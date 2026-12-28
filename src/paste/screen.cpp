#include "screen.hpp"

#include "../base/text.hpp"

#include <algorithm>
#include <array>

namespace cex {
namespace {

std::string utf8(std::u16string_view s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        const auto pair = [&](size_t at, char16_t first) { return at < s.size() && (s[at] & 0xfc00) == first; };
        if (pair(i, 0xd800) && pair(i + 1, 0xdc00)) append(out, 0x10000 + ((s[i] & 0x3ff) << 10) + (s[i + 1] & 0x3ff)), ++i;
        else if ((s[i] & 0xf800) != 0xd800) append(out, s[i]);  // Not the half of a character at the end of a range.
    }
    return out;
}
std::string text_of(Element & e, const char * attribute) { return utf8(e.text(attribute).value_or(u"")); }

// The address of a page, without a password and without the query, which can have secrets. Empty if it is not a web page.
std::string clean_url(std::string_view url) {
    if (url.size() > 4096 || std::ranges::any_of(url, [](unsigned char c) { return c < ' ' || c == 0x7f; })) return {};
    const size_t scheme = url.find("://");
    if (scheme == url.npos || !(equal_ascii(url.substr(0, scheme), "https") || equal_ascii(url.substr(0, scheme), "http"))) return {};
    const auto   page = url.substr(scheme + 3, url.find_first_of("?#", scheme + 3) - (scheme + 3));
    const size_t path = std::min(page.find('/'), page.size());
    const auto   host = page.substr(0, path).substr(page.substr(0, path).rfind('@') + 1);
    if (host.empty() || host.size() > 1000) return {};
    const auto site = lower_ascii(url.substr(0, scheme + 3)) + lower_ascii(host);
    return site.size() + page.size() - path <= 1024 ? site + std::string(page.substr(path)) : site;
}

ScreenText read_text(Element & focus) {
    constexpr int64_t kBefore = 384, kAfter = 128;
    const auto        caret = focus.caret();
    ScreenText        out{ .knows_caret = caret.has_value() };
    if (const auto window = focus.element("AXWindow")) out.title = cut(text_of(*window, "AXTitle"), 512);
    if (caret) {
        if (const auto before = focus.text(std::max<int64_t>(*caret - kBefore, 0), std::min(*caret, kBefore))) {
            out.before = utf8(*before);
            out.after  = utf8(focus.text(*caret, std::clamp<int64_t>(focus.length().value_or(0) - *caret, 0, kAfter)).value_or(u""));
            return out;
        }
    }
    // Some apps tell only the whole text.
    const auto             all  = focus.text("AXValue").value_or(u"");
    const auto             size = static_cast<int64_t>(all.size()), at = std::min(caret.value_or(size), size);
    const std::u16string_view view = all;
    out.before = utf8(view.substr(std::max<int64_t>(at - kBefore, 0), std::min(at, kBefore)));
    out.after  = utf8(view.substr(at, kAfter));
    return out;
}

// The page in the window, and not the page of a frame in it. So the way up must reach the window.
std::string read_page_url(Element & focus) {
    std::string              url;
    std::unique_ptr<Element> parent;
    Element *                e = &focus;
    for (int depth = 0; depth < 48; ++depth) {
        const auto role = e->text("AXRole");
        if (!role) break;
        if (role == u"AXWindow" || role == u"AXApplication") {
            if (url.empty()) break;
            return url;
        }
        if (role == u"AXWebArea") url = clean_url(text_of(*e, "AXURL"));
        auto up = e->element("AXParent");
        if (!up) break;
        parent = std::move(up);
        e      = parent.get();
    }
    const auto window = focus.element("AXWindow");
    return window ? clean_url(text_of(*window, "AXDocument")) : std::string();
}

bool takes_text(Element & focus) {
    constexpr std::array<std::u16string_view, 4> kRoles{ u"AXTextField", u"AXTextArea", u"AXComboBox", u"AXSearchField" };
    return std::ranges::contains(kRoles, focus.text("AXRole").value_or(u"")) || focus.can_move_caret();
}

// Asks on another thread. The result is `T{}` for a password field.
template <class T> Task<T> ask(const std::function<decltype(focused_element)> & focus, T (*question)(Element &), std::chrono::nanoseconds each, std::chrono::nanoseconds all) {
    const auto open = focus;  // `focus` can be gone after the wait.
    T          answer{};
    co_await background();
    if (const auto e = open(each, all); e && e->text("AXSubrole") != u"AXSecureTextField") answer = question(*e);
    co_await main_thread();
    co_return answer;
}

}  // namespace

Task<ScreenText>  Screen::text() { return ask(focus_, read_text, 12ms, 100ms); }
Task<std::string> Screen::page_url() { return ask(focus_, read_page_url, 8ms, 40ms); }
Task<bool>        Screen::in_text_field() { return ask(focus_, takes_text, 8ms, 40ms); }

}  // namespace cex
