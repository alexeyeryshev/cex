// A page with an `AddBar` in its window, and what the user does there. For the tests of Vocabulary and Modes.
#pragma once
#include "main_window.hpp"

namespace cex {

struct ListPage : TestWindow {
    using Change = std::function<void(Settings &)>;
    ListPage(Tab tab, const Make & make, const Change & before = {}, const TestLook & look = {})
        : TestWindow({ { tab, make } }, look, [&](TestWindow & w) {
              if (before) (void) w.settings.update(before);
          }) {}

    // The controls with this role and this name, from top to bottom. An empty text fits all of them.
    [[nodiscard]] std::vector<ui::AxNode> all(std::string_view role, std::string_view name = {}) {
        std::vector<ui::AxNode> out;
        for (const ui::AxNode & n : stage.ui().nodes())
            if ((role.empty() || n.role == role) && (name.empty() || n.label == name)) out.push_back(n);
        return out;
    }
    [[nodiscard]] std::string note() { return all("text").at(0).label; }
    // The texts of the two open fields: "left|right".
    [[nodiscard]] std::string fields() { return all("field").at(0).value + "|" + all("field").at(1).value; }

    void enter() { stage.key(key::enter); }
    void escape() { stage.key(key::escape); }
    void write(std::string_view left, std::string_view right) { stage.type(left), stage.key(key::tab), stage.type(right); }
    void add(std::string_view left, std::string_view right) { write(left, right), enter(); }
    // Clicks with the pointer on control number `i` with this name.
    void click(std::string_view name, size_t i = 0) {
        const auto found = all("", name);
        CHECK(i < found.size());
        if (i < found.size()) stage.click(found[i].rect.center());
    }
    // Waits for work that ends later.
    bool later(std::string_view text) {
        return run_until([&] { return stage.advance(0.01), note() == text; });
    }
};

}  // namespace cex
