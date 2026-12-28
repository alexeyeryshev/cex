#include "pins.hpp"

#include "../ui/glass.hpp"
#include "screenshot.hpp"

namespace cex {
using namespace ui;
namespace {
constexpr float  kRadius = 12, kPuck = 26, kEdge = 8 + kPuck / 2, kStagger = 24;
constexpr Size   kMin{ 120, 80 };
constexpr size_t kMaxPins = 12;
}  // namespace

Size pin_size(Size pixels, float screen_scale, Rect visible) {
    const Size  s{ std::max(pixels.w / screen_scale, 1.f), std::max(pixels.h / screen_scale, 1.f) };
    const Size  max{ std::max(kMin.w, visible.w * 0.65f), std::max(kMin.h, visible.h * 0.65f) };
    const float fits = std::min(max.w / s.w, max.h / s.h), k = std::min(std::max({ kMin.w / s.w, kMin.h / s.h, 1.f }), fits);
    // A long thin picture gets a free area around it, so that its buttons have room.
    return { std::round(std::clamp(s.w * k, kMin.w, max.w)), std::round(std::clamp(s.h * k, kMin.h, max.h)) };
}
float pin_zoom(Size size, float zoom) {
    const float min = std::min(std::max({ 0.25f, 64 / size.w, 48 / size.h }), 4.f);
    return std::clamp(zoom, min, 4.f);
}

// --- A pin ------------------------------------------------------------------------------------------------------

void PinView::draw(Ui & ui) {
    using enum PinAction;
    Canvas &      c   = ui.canvas();
    const Rect    all = ui.bounds();
    const Event & e   = ui.event();
    const bool    dark = ui.theme().dark, here = ui.handling() && ui.hovers(all);

    c.fill(all, dark ? glass::kSmoke : glass::kPaper, kRadius);
    {
        const auto shape = c.clip(all, kRadius);
        c.image(all, picture_);
    }
    c.border(all, { dark ? gray(255, 0.24f) : gray(0, 0.14f), 0.5f }, kRadius);
    {
        const auto group = c.alpha(ui.animate(ui.hovers(all), 40));
        if (glass::puck(ui, { kEdge, kEdge }, kPuck, "xmark", "Close")) action(close);
        if (all.w >= 116) {
            if (glass::puck(ui, { all.right() - kEdge, kEdge }, kPuck, "1.magnifyingglass", "Reset Size")) action(reset);
            if (glass::puck(ui, { all.right() - kEdge - kPuck - 6, kEdge }, kPuck, "doc.on.doc", "Copy Image")) action(copy);
        }
    }

    if (here && e.kind == Event::Kind::down && e.clicks == 2) ui.take_event(), action(close);
    if (here && e.kind == Event::Kind::scroll) ui.take_event(), zoom(std::exp(e.scroll.y * 0.004f));
    if (here && e.kind == Event::Kind::pinch && e.scroll.y > -0.9f) ui.take_event(), zoom(1 + e.scroll.y);
    if (here && e.kind == Event::Kind::right_down) {
        ui.take_event();
        const auto item = [&](std::string title, PinAction a) {
            return MenuItem{ .title = std::move(title), .action = [this, a, keep = alive_.weak()] {
                                if (!keep.expired()) action(a);
                            } };
        };
        ui.menu(ui.pointer(), { item("Copy Image", copy), item("Reset Size", reset), item("Reveal in Finder", reveal), MenuItem::line(), item("Close", close), item("Close All Pins", close_all) });
    }
    if (ui.key(key::escape) || ui.command(key::w)) action(close);
    if (ui.command(key::c)) action(copy);
    if (const auto typed = ui.typed(); typed == "+" || typed == "=") zoom(1.1f);
    else if (typed == "-") zoom(1 / 1.1f);
    else if (typed == "0") action(reset);
}

// --- All pins ---------------------------------------------------------------------------------------------------

struct Pins::Pin {
    Pin(std::string p, Image picture, Size s) : path(std::move(p)), view(std::move(picture)), size(s) {}
    std::string             path;
    PinView                 view;
    Size                    size;  // At zoom 1.
    float                   zoom = 1;
    std::unique_ptr<Window> window;
    Subscription            appearance;
};

Pins::~Pins() = default;

void   Pins::open(const std::string & path) { start(load(path)); }
Task<> Pins::load(std::string path) {
    const auto keep = alive_.weak();
    co_await background();
    auto picture = load_picture(path);
    co_await main_thread();
    if (keep.expired() || !picture) co_return;
    if (pins_.size() >= kMaxPins) close(0);

    const Screen s     = screen_at(screen_pointer());
    const Size   size  = pin_size(picture->pixels(), s.scale, s.visible);
    const float  shift = static_cast<float>(pins_.size() % 6) * kStagger;
    const auto   pin   = std::make_shared<Pin>(std::move(path), std::move(*picture), size);
    pin->view.action   = [this, p = pin.get()](PinAction a) { act(*p, a); };
    pin->view.zoom     = [this, p = pin.get()](float factor) { zoom(*p, p->zoom * factor); };
    pins_.push_back(pin);
    if (!windows_) co_return;

    Rect r = s.visible.centered(size).moved(shift, shift);
    r      = { std::round(std::min(r.x, s.visible.right() - r.w)), std::round(std::min(r.y, s.visible.bottom() - r.h)), r.w, r.h };
    pin->window = std::make_unique<Window>(WindowOptions{ .kind = WindowOptions::Kind::panel, .frame = r, .clear = true, .draggable = true, .hidden_in_captures = true }, [p = pin.get()](Ui & ui) {
        if (ui.handling() && ui.event().kind == Event::Kind::down) p->window->show();  // Takes the keyboard.
        p->view.draw(ui);
    });
    const auto follow = [w = pin->window.get()] { w->set_theme(make_theme(system_is_dark(), false)); };
    follow(), pin->appearance = on_system_appearance(follow);
    pin->window->set_alpha(0), pin->window->show(false), pin->window->set_alpha(1, 160ms);
}

void Pins::act(Pin & pin, PinAction a) {
    const auto index = static_cast<size_t>(std::ranges::find(pins_, &pin, &std::shared_ptr<Pin>::get) - pins_.begin());
    switch (a) {
        case PinAction::close: return close(index);
        case PinAction::close_all: return close_all();
        case PinAction::reset: return zoom(pin, 1);
        case PinAction::copy: return copy ? copy(pin.path, pin.view.picture()) : void();
        case PinAction::reveal: return reveal ? reveal(pin.path) : void();
    }
}
void Pins::zoom(Pin & pin, float to) {
    pin.zoom = pin_zoom(pin.size, to);
    if (pin.window) pin.window->set_frame(pin.window->frame().centered({ std::round(pin.size.w * pin.zoom), std::round(pin.size.h * pin.zoom) }));
}
void Pins::close(size_t index) {
    if (index >= pins_.size()) return;  // It closes already.
    const auto pin = pins_[index];
    pins_.erase(pins_.begin() + static_cast<ptrdiff_t>(index));
    if (pin->window) pin->window->set_ignores_mouse(true), pin->window->set_alpha(0, 120ms);
    after(140ms, [pin] {});  // The view of this pin can be the caller, so the pin ends later.
}
void Pins::close_all() {
    while (!pins_.empty()) close(pins_.size() - 1);
}

}  // namespace cex
