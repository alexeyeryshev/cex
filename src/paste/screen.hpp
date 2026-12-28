// What the app in front tells about the place of the caret: the text around it, the window, and the web page.
//
//     Screen screen;
//     const ScreenText t = co_await screen.text();
//
// Another process gives the answers, and a busy app answers late. So the questions run on a background thread, and each one
// has a time limit. While the user types a password, there are no answers. Never write these texts into a log.
#pragma once
#include "../base/async.hpp"

#include <functional>

namespace cex {

// A control of another app: a text field, a web page, or a window. An answer is empty if the app does not give it in time.
// Positions in a text count UTF-16 units.
class Element {
  public:
    virtual ~Element() = default;
    virtual std::optional<std::u16string> text(const char * attribute)       = 0;  // Also of a URL.
    virtual std::optional<std::u16string> text(int64_t from, int64_t count)  = 0;
    virtual std::optional<int64_t>        length()                           = 0;
    virtual std::optional<int64_t>        caret()                            = 0;  // Or the start of the selection.
    virtual bool                          can_move_caret()                   = 0;
    virtual std::unique_ptr<Element>      element(const char * attribute)    = 0;
};
// The control with the keyboard. The limits are for each question, and for all questions to it and to its parents.
std::unique_ptr<Element> focused_element(std::chrono::nanoseconds each, std::chrono::nanoseconds all);

struct ScreenText {
    std::string title;          // Of the window.
    std::string before, after;  // The text next to the caret, at most 384 and 128 characters.
    bool        knows_caret = false;
};

class Screen {
  public:
    explicit Screen(std::function<decltype(focused_element)> focus = focused_element) : focus_(std::move(focus)) {}

    Task<ScreenText>  text();
    Task<std::string> page_url();  // "https://github.com/hex", without the query. Empty if the app shows no page.
    Task<bool>        in_text_field();

  private:
    std::function<decltype(focused_element)> focus_;
};

}  // namespace cex
