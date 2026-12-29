#include "hud.hpp"

#include "../ui/glass.hpp"

#include <numbers>

namespace cex {

using namespace ui;
using namespace ui::glass;
using rec::Track;

namespace {

constexpr float            kStep = 34, kTools = 142, kToolsEnd = kTools + 4 * kStep + kButton, kEdge = 4;
constexpr std::string_view kProcessing = "Processing…";

}  // namespace

void RecordingHud::show(Show what, uint32_t display) {
    if (what == show_) return;
    const bool first = show_ == Show::nothing;
    show_ = what;
    asks_ = false;
    if (what == Show::nothing) return void(window_.reset());
    if (!windows_) return;
    if (first) {
        const auto   all = screens();
        const auto   it  = std::ranges::find(all, display, &Screen::id);
        const Screen on  = display && it != all.end() ? *it : screen_at(screen_pointer());
        frame_ = { std::round(on.frame.x + (on.frame.w - kWindow.w) / 2), on.frame.bottom() - 54 - kBar.h - kBar.y, kWindow.w, kWindow.h };
        window_ = std::make_unique<Window>(
            WindowOptions{ .kind = WindowOptions::Kind::panel, .title = "Recording", .frame = frame_, .clear = true, .shadow = false, .takes_keys = false, .above = kAboveMenus + 10,
                           .hidden_in_captures = true },
            [this](Ui & ui) { draw(ui); });
    }
    window_->set_ignores_mouse(what == Show::processing);
    window_->show(false);
    window_->redraw();
}
void RecordingHud::refresh() {
    if (window_) window_->redraw();
}

void RecordingHud::draw(Ui & ui) {
    Rect  r    = kBar;
    Glass look{ .radius = kPillHeight / 2, .tint = fade(kSmoke, 0.5f), .clear = true, .enter = 0.94f };
    if (show_ == Show::live) return ui.glass(r, look, [&] { draw_bar(ui, r); });
    if (show_ != Show::processing) return;
    r.w = 38 + std::ceil(text_width(kProcessing, kBody)) + 18;  // In the middle of the bar that was there.
    r.x = std::round(kBar.center().x - r.w / 2);
    ui.glass(r, look, [&] { draw_processing(ui, r); });
}

void RecordingHud::draw_bar(Ui & ui, Rect bar) {
    Canvas &    c   = ui.canvas();
    const float mid = bar.center().y, end = bar.x + kToolsEnd;
    // The user can move the bar with each part of it. Such a drag is not a click.
    const auto clicked = [&](const Touch & t) {
        if (t.dragging && ui.handling() && window_) {
            const Point pointer = screen_pointer();
            window_->set_frame(frame_ = dragged_frame(kBar, kWindow, t.start, pointer, screen_at(pointer).frame, kEdge));
        }
        return t.clicked && !t.dropped;
    };
    {
        const auto  a     = ui.area({ bar.x, bar.y, 44, bar.h });
        const Touch t     = ui.touch({ bar.x, bar.y, 86, bar.h }, { .label = "Stop Recording", .cursor = Cursor::hand });
        const float hover = ui.animate(t.hover, 52), press = ui.animate(t.press, t.press ? 57 : 18);
        const Rect  disc{ bar.x + 6, bar.y + 6, kButton, kButton };
        c.fill(disc, press > 0 ? mix(kRed, rgb(0xc4261e), press) : mix(kRed, rgb(0xff6a60), 0.55f * hover), kButton / 2);
        glass::symbol(c, disc, "stop.fill", 12, kWhite);
        if (clicked(t)) stop();
    }
    {
        const Rect r{ bar.x + 48, bar.y, 38, bar.h };
        const auto a       = ui.area(r);
        const auto now     = elapsed ? elapsed() : std::chrono::milliseconds{};
        const auto seconds = now.count() / 1000;
        c.text(r, std::format("{}:{:02}", seconds / 60, seconds % 60), kClock, gray(255, kInk));
        ui.frame_after(std::chrono::milliseconds(1000 - now.count() % 1000));
    }

    const auto button = [&](Rect r, std::string_view label, const ControlOptions & o) {
        const auto s = ui.scope(label);
        return control(ui, r, label, o);
    };
    if (asks_) {
        // The question goes away after some time without the pointer.
        if (ui.handling()) touched_ = true;
        else if (std::exchange(touched_, false)) asked_ = ui.time() + 4;
        else if (ui.time() >= asked_) ui.hovered() ? void(asked_ = ui.time() + 0.5) : void(asks_ = false);
        ui.frame_after(std::chrono::milliseconds(static_cast<int>(std::max(asked_ - ui.time(), 0.0) * 1000) + 1));
        const float left = bar.x + 92, w = std::ceil(text_width("Keep Recording", kBody)) + 32;
        const auto  no  = button({ left, bar.y + 6, end - w - 6 - left, kButton }, "Discard", { .fill = Fill::soft });
        const auto  yes = button({ end - w, bar.y + 6, w, kButton }, "Keep Recording", { .fill = Fill::soft });
        c.text(no.rect, "Discard", kBody, rgb(0xff6961), Align::center);
        c.text(yes.rect, "Keep Recording", kBody, gray(255, kInk), Align::center);
        if (clicked(yes.touch)) asks_ = false;
        if (clicked(no.touch)) discard();
    } else {
        draw_meter(ui, { bar.x + 94, mid - 11, 7 * 4.5f, 22 });
        seam(c, bar.x + 133, mid, 18, gray(255, kHair + 0.04f));
        const struct {
            std::string_view label, on, off;
            bool *           value;
            bool             gone;
        } tools[] = {
            { "Microphone", "mic.fill", "mic.slash.fill", &controls_.options.microphone, controls_.no_microphone },
            { "System Audio", "speaker.wave.2.fill", "speaker.slash.fill", &controls_.options.system_audio, controls_.no_system_audio },
            { "Camera", "video.fill", "video.slash.fill", &controls_.camera, controls_.no_camera },
            { "Draw", "pencil", "pencil", &controls_.drawing, false },
            { "Discard Recording", "trash", "trash", nullptr, false },
        };
        float x = bar.x + kTools;
        for (const auto & t : tools) {
            const bool    on = !t.gone && t.value && *t.value;
            // The symbol tells what the recording contains. Only the drawing, which changes what a click does, has a light.
            const Control b  = button({ x, bar.y + 6, kButton, kButton }, t.label, { .on = on && t.value == &controls_.drawing, .enabled = !t.gone, .low = true });
            const float   up = ui.animate(on || b.touch.hover, 30);
            glass::symbol(c, b.rect, on ? t.on : t.off, 14, gray(255, t.gone ? 0.30f : std::lerp(kInk2, kInk + 0.03f, up)));
            x += kStep;
            if (!clicked(b.touch) || t.gone) continue;
            if (t.value) *t.value = !*t.value, changed();
            else asks_ = touched_ = true;
        }
    }

    const Touch grip = ui.touch({ end, bar.y, bar.right() - end, bar.h }, { .label = "Move", .role = "image", .cursor = Cursor::grab });
    if (grip.dragging && ui.handling()) ui.cursor(Cursor::grabbing);
    (void) clicked(grip);
    for (int i = 0; i < 6; ++i)
        c.fill({ bar.right() - 25.5f + 5 * static_cast<float>(i % 2), mid - 6 + 5 * static_cast<float>(i / 2), 2, 2 }, gray(255, grip.hover ? kInk2 : kInk3), 1);
}

// The voice, or what the Mac plays if the recording has no voice.
void RecordingHud::draw_meter(Ui & ui, Rect r) {
    const auto               a     = ui.area(r.inset(-2));
    const RecordingOptions & o     = controls_.options;
    const Track              track = o.microphone ? Track::microphone : Track::system;
    if (level && !ui.drawing() && !ui.handling()) {
        if (const float now = level(track); now > 0) meter_.feed(now / 8);  // The recorder reports peaks at 2.5 times, and speech has peaks of about 3 times its RMS.
        const bool moves = meter_.step(ui.time() - std::exchange(metered_, ui.time()));
        if (moves || o.microphone || o.system_audio) ui.frame_after(std::chrono::milliseconds(moves ? 0 : 66));
    }
    meter_.draw(ui.canvas(), r, { .still = reduce_motion() });
}

void RecordingHud::draw_processing(Ui & ui, Rect pill) {
    const Point middle{ pill.x + kPillHeight / 2, pill.center().y };
    const float head = static_cast<float>(std::fmod(ui.time() * 8, 8));
    for (int i = 0; i < 8; ++i) {
        const auto turn = ui.canvas().transform(middle, 1, 1, static_cast<float>(i) * std::numbers::pi_v<float> / 4);
        ui.canvas().fill({ middle.x - 1, middle.y - 7.5f, 2, 4.5f }, gray(255, std::max(0.20f, 0.95f - std::fmod(head - static_cast<float>(i) + 8, 8.f) / 7.5f)), 1);
    }
    ui.canvas().text({ pill.x + 38, pill.y, pill.w - 38, pill.h }, kProcessing, kBody, gray(255, kInk));
    ui.frame_after(std::chrono::milliseconds(reduce_motion() ? 125 : 0));
}

}  // namespace cex
