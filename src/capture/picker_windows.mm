#include "picker.hpp"

#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>

namespace cex {
namespace {

std::string screen_name(uint32_t id) {
    for (NSScreen * s in NSScreen.screens)
        if ([s.deviceDescription[@"NSScreenNumber"] unsignedIntValue] == id) return s.localizedName.UTF8String;
    return "Display";
}
std::vector<PickerView::Screen> all_screens() {
    std::vector<PickerView::Screen> out;
    for (const ui::Screen & s : ui::screens()) out.push_back({ .id = s.id, .name = screen_name(s.id), .frame = s.frame });
    return out;
}
size_t screen_with_pointer() {
    const auto all = ui::screens();
    const auto s   = std::ranges::find_if(all, [p = ui::screen_pointer()](const ui::Screen & v) { return v.frame.contains(p); });
    return s == all.end() ? 0 : static_cast<size_t>(s - all.begin());
}

}  // namespace

Picker::Picker(Options options, std::vector<FrozenScreen> frozen) : view_(options, all_screens(), screen_with_pointer()) {
    for (size_t i = 0; i < view_.screens.size(); ++i) {
        ui::WindowOptions o{ .kind = ui::WindowOptions::Kind::overlay, .title = "Capture", .frame = view_.screens[i].frame, .clear = true, .shadow = false, .hidden_in_captures = true };
        windows_.push_back(std::make_unique<ui::Window>(o, [this, i](ui::Ui & ui) { view_.draw(ui, i); }));
        o.takes_keys = false, o.ignores_mouse = true;
        pictures_.push_back(std::make_unique<ui::Window>(o, [](ui::Ui &) {}));
    }
    view_.done    = [this](std::optional<Selection> s) { if (done) done(std::move(s)); };
    view_.dirty   = [this](size_t i, ui::Rect r) { if (!r.empty()) windows_[i]->redraw(r); };
    view_.changed = [this] {
        if (!view_.shows_frozen()) frozen_.clear();
        show_frozen();
        for (const auto & w : windows_) w->redraw();
    };
    set_frozen(std::move(frozen));
    for (const auto & w : pictures_) w->show(false);
    for (const auto & w : windows_) w->show(false);
    if (const size_t i = screen_with_pointer(); i < windows_.size()) windows_[i]->show(true);  // The one with the toolbar gets the keyboard.
}
Picker::~Picker() = default;

void Picker::set_frozen(std::vector<FrozenScreen> frozen) {
    if (!view_.shows_frozen()) return;
    frozen_ = std::move(frozen);
    for (auto & s : view_.screens)
        if (const auto f = std::ranges::find(frozen_, s.id, &FrozenScreen::display); f != frozen_.end()) s.frozen = f->image;
    show_frozen();
}
// The window server shows the pictures, so the overlay above them draws only what moves.
void Picker::show_frozen() {
    [CATransaction begin];
    CATransaction.disableActions = YES;
    for (size_t i = 0; i < pictures_.size(); ++i) {
        CALayer * const layer = pictures_[i]->content().layer;
        for (CALayer * old in [layer.sublayers copy]) [old removeFromSuperlayer];
        if (!view_.screens[i].frozen) continue;
        CALayer * const picture  = [CALayer layer];
        picture.frame            = layer.bounds;
        picture.contents         = (__bridge id)view_.screens[i].frozen.cg();
        picture.magnificationFilter = kCAFilterNearest;
        [layer addSublayer:picture];
    }
    [CATransaction commit];
}

}  // namespace cex
