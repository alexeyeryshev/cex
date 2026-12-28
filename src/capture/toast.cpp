#include "toast.hpp"

#include "../ui/glass.hpp"

#include <numbers>

namespace cex {
using namespace ui;
namespace {
constexpr float kTextX = 40, kTextEnd = 18, kCloseEnd = 46, kMaxWidth = 520;
}

Size Toast::size() const {
    // An even width, so that the pill is sharp in the center of the screen.
    const float w = kTextX + glass::width(text_) + (error_ ? kCloseEnd : kTextEnd);
    return { std::min(std::ceil(w / 2) * 2, kMaxWidth), glass::kPillHeight };
}

void Toast::progress(std::string text) { close_.stop(), show(std::move(text), false); }
void Toast::error(std::string text) { show(std::move(text), true), close_ = Timer::once(6500ms, [this] { hide(); }); }
void Toast::hide() {
    close_.stop(), text_.clear();
    if (!window_) return;
    window_->hide();
    on_main([w = std::move(window_)] {});  // The close button is in this window.
}

void Toast::show(std::string text, bool error) {
    text_ = std::move(text), error_ = error;
    if (!windows_) return;
    const Screen s = screen_at(screen_pointer());
    const Size   z = size();
    const Rect   r{ s.visible.center().x - z.w / 2, std::max(s.visible.y, s.frame.y + s.notch_height) + 12, z.w, z.h };
    if (!window_) {
        const WindowOptions o{ .kind = WindowOptions::Kind::overlay, .frame = r, .clear = true, .takes_keys = false, .hidden_in_captures = true };
        window_ = std::make_unique<Window>(o, [this](Ui & ui) { draw(ui); });
        window_->show(false);
    }
    window_->set_ignores_mouse(!error), window_->set_frame(r), window_->redraw();
}

void Toast::draw(Ui & ui) {
    const Rect all = ui.bounds();
    ui.glass(all, { .radius = all.h / 2, .tint = fade(glass::kSmoke, 0.5f), .clear = true, .enter = 0.92f }, [&] {
        Canvas &   c = ui.canvas();
        const Rect badge{ 12, 12, 20, 20 };
        if (error_) {
            glass::symbol(c, badge.moved(0, -0.5f).center(), "exclamationmark.triangle.fill", 15.5f, glass::kAmber);
            if (glass::icon(ui, { all.right() - 38, 6, 32, 32 }, "xmark", "Close", { .low = true }, 11.5f, Weight::semibold)) hide();
        } else {
            // An arc that turns: its head is bright, and its tail fades.
            const auto      a    = ui.area(badge);
            constexpr float step = 2 * std::numbers::pi_v<float> / 40;
            const float     turn = static_cast<float>(std::fmod(ui.time(), 0.9) / 0.9) * 40 * step;
            c.stroke(Path().ellipse(badge.inset(3)), gray(255, 0.13f), { .width = 2 });
            for (int i = 0; i < 32; ++i) {
                const float from = turn + static_cast<float>(i) * step;
                c.stroke(Path().arc(badge.center(), 7, from, from + step * 1.1f), gray(255, std::pow(static_cast<float>(i + 1) / 32, 1.6f)), { .width = 2, .round = i == 31 });
            }
            ui.frame_after(16ms);
        }
        c.text({ kTextX, 0, all.w - kTextX - (error_ ? kCloseEnd : kTextEnd) + 0.5f, all.h }, text_, glass::kBody, glass::ink(true, glass::kInk));
    });
}

}  // namespace cex
