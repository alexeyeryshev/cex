#include "picker.hpp"

#include "../base/log.hpp"
#include "../base/text.hpp"
#include "../system/clipboard.hpp"
#include "../ui/window.hpp"

namespace cex {
namespace {

constexpr size_t   kRecent = 32;
constexpr ui::Rect kCard{ 40, 30, PasteCard::kSize.w, PasteCard::kSize.h };  // In the window, with room for the shadow of the glass.
constexpr ui::Size kWindow{ kCard.w + 2 * kCard.x, kCard.bottom() + 52 };

}  // namespace

struct PastePicker::Panel {
    Panel(AppInfo to, std::vector<PickItem> items) : target(std::move(to)), card(std::move(items), now_ms()) {}
    AppInfo                   target;
    PasteCard                 card;
    std::optional<ui::Window> window;
    Subscription              on_key;
    bool                      had_keyboard = false;
};
PasteCard * PastePicker::card() { return panel_ ? &panel_->card : nullptr; }

std::vector<PickItem> PastePicker::items() const {
    std::vector<PickItem> out = hooks_.captures ? hooks_.captures() : std::vector<PickItem>();
    if (const auto history = history_.open()) {
        for (const Entry & e : history->find("", kRecent))
            if (!trim(e.text).empty()) out.push_back(PickItem::dictation(e, app_name(std::string(e.app))));
    } else {
        log("paste picker: {}", history.error().message);
    }
    std::ranges::stable_sort(out, std::greater{}, &PickItem::at_ms);
    if (out.size() > kRecent) out.resize(kRecent);
    return out;
}

bool PastePicker::open() {
    auto recent = items();
    if (recent.empty()) return false;
    panel_     = std::make_shared<Panel>(front_app(), std::move(recent));
    Panel & p  = *panel_;
    p.card.act = [this, keep = alive_.weak()](PasteCard::Action a, PickItem item) {
        // An action can close the window, so it waits for the end of the event.
        on_main([this, keep, a, item = std::move(item)] {
            if (!keep.expired()) act(a, item);
        });
    };
    if (!windows_) return true;

    const ui::Rect at = ui::screen_at(ui::screen_pointer()).visible.centered(PasteCard::kSize);
    p.window.emplace(
        ui::WindowOptions{
            .kind   = ui::WindowOptions::Kind::panel,
            .frame  = ui::Rect{ std::round(at.x) - kCard.x, std::round(at.y) - kCard.y, kWindow.w, kWindow.h },
            .clear  = true,
            .shadow = false,
        },
        [&card = p.card](ui::Ui & ui) { card.draw(ui, kCard); });
    p.card.changed = [&w = *p.window] { w.redraw(); };
    // A click in another window closes the picker.
    p.on_key = p.window->key_changed.connect([&p] {
        if (p.window->key()) p.had_keyboard = true;
        else if (p.had_keyboard) p.card.act(PasteCard::Action::close, {});
    });
    p.window->set_theme(PasteCard::theme());
    p.window->set_alpha(0);
    p.window->show();
    p.window->set_alpha(1, 120ms);
    return true;
}

void PastePicker::hide(bool animated) {
    const auto old = std::exchange(panel_, nullptr);
    if (!old || !old->window || !animated) return;
    old->on_key.stop();
    old->window->set_ignores_mouse(true);
    old->window->set_alpha(0, 90ms);
    after(100ms, [old] {});
}

void PastePicker::act(PasteCard::Action a, const PickItem & item) {
    if (!panel_) return;
    switch (a) {
        case PasteCard::Action::close: return close();
        case PasteCard::Action::open: return close(), reveal_file(item.path);
        case PasteCard::Action::copy: {
            const PickContent c = content_of(item);
            return c.text.empty() ? void(clipboard::copy_file(c.file)) : clipboard::copy(c.text);
        }
        case PasteCard::Action::paste: {
            const AppInfo to = panel_->target;
            hide(false);
            return start(paste_after_close(item, to));
        }
    }
}

bool PastePicker::paste_latest() {
    auto recent = items();
    if (!trim(last_.text).empty() && (recent.empty() || recent.front().at_ms < last_.at_ms)) recent.insert(recent.begin(), last_);
    if (!recent.empty()) start(paste(std::move(recent.front()), front_app()));
    return !recent.empty();
}
// The window of the app gets the keyboard back a moment after the panel is gone.
Task<> PastePicker::paste_after_close(PickItem item, AppInfo to) {
    const auto keep = alive_.weak();
    co_await sleep(40ms);
    for (int i = 0; i < 13 && front_app().pid != to.pid; ++i) co_await sleep(20ms);
    if (!keep.expired()) co_await paste(std::move(item), std::move(to));
}
Task<> PastePicker::paste(PickItem item, AppInfo to) {
    const auto  keep = alive_.weak();
    PickContent c    = content_of(item, to.bundle_id);
    if (!c.file.empty()) {
        hooks_.paste_file(std::move(c.file), to);
        if (!c.text.empty()) co_await sleep(160ms);
    }
    if (!keep.expired() && !c.text.empty()) hooks_.paste_text(std::move(c.text), to);
}

}  // namespace cex
