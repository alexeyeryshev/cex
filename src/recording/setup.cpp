#include "setup.hpp"

#include "../audio/microphone.hpp"
#include "../ui/glass.hpp"

namespace cex {

using namespace ui;
using namespace ui::glass;

namespace {

constexpr float            kMinSide = 32, kHandleHit = 22, kPad = 12, kGap = 8, kInset = 10, kDeviceRow = 32, kOptionRow = 36, kHeadRow = 28, kRuleRow = 13;
constexpr Size             kCard{ 298, 184 };
constexpr std::string_view kPrompt = "Drag to select an area to record", kHint = "Drag to reposition · Return to record";

Color white(float strength) { return gray(255, strength); }

// The options with a page of their own.
struct Choice {
    std::string_view                title, hint;
    std::array<std::string_view, 4> names;
    int (*get)(const RecordingControls &);
    void (*set)(RecordingControls &, int);
};
constexpr int    kHeights[]   = { 0, 1440, 1080, 720 };
constexpr double kQualities[] = { 0.6, 1, 1.6 };
template <class T, size_t n> int index_of(const T (&all)[n], T value, int otherwise) {
    const auto it = std::ranges::find(all, value);
    return it == std::end(all) ? otherwise : static_cast<int>(it - all);
}
constexpr Choice kChoices[] = {
    { "Maximum size", "The recording keeps its aspect ratio. Original applies no size limit.", { "Original", "1440p", "1080p", "720p" },
      [](const RecordingControls & c) { return index_of(kHeights, c.options.max_height, 0); }, [](RecordingControls & c, int i) { c.options.max_height = kHeights[i]; } },
    { "Frame rate", "60 fps keeps motion smooth. 30 fps produces smaller files.", { "60 fps", "30 fps" },
      [](const RecordingControls & c) { return c.options.frame_rate == 30 ? 1 : 0; }, [](RecordingControls & c, int i) { c.options.frame_rate = i ? 30 : 60; } },
    { "Video codec", "H.264 works with more players. HEVC saves space and supports up to 5K.", { "H.264", "HEVC" },
      [](const RecordingControls & c) { return c.options.codec == VideoCodec::hevc ? 1 : 0; }, [](RecordingControls & c, int i) { c.options.codec = i ? VideoCodec::hevc : VideoCodec::h264; } },
    { "Quality", "Higher quality keeps small text sharper and increases file size.", { "Standard", "High", "Max" },
      [](const RecordingControls & c) { return index_of(kQualities, c.options.quality, 1); }, [](RecordingControls & c, int i) { c.options.quality = kQualities[i]; } },
    { "Camera frame", "Applies to the camera overlay. Its size adapts to the selected area.", { "Circle", "Square", "Portrait" },
      [](const RecordingControls & c) { return static_cast<int>(c.frame); }, [](RecordingControls & c, int i) { c.frame = static_cast<CameraFrame>(i); } },
};

// A row of a menu. Returns true after a click.
bool row(Ui & ui, Rect r, std::string_view label, std::string_view value = {}, std::string_view mark = {}, float left = kInset) {
    const auto    s = ui.scope(label);
    const Control b = control(ui, r, label, { .radius = kRowRadius });
    if (!mark.empty()) glass::symbol(ui.canvas(), Point{ r.x + (mark == "checkmark" ? 16 : 15), r.center().y }, mark, 11, white(mark == "checkmark" ? kInk : kInk2), Weight::semibold);
    ui.canvas().text(r.inset(left, 0), label, mark == "chevron.left" ? kStrong : kLead, white(kInk));
    if (value.empty()) return b.clicked;
    ui.canvas().text({ r.x, r.y, r.w - 22, r.h }, value, kLead, white(kInk2), Align::right);
    glass::symbol(ui.canvas(), Point{ r.right() - 13, r.center().y }, "chevron.right", 9.5f, white(kInk3), Weight::semibold);
    return b.clicked;
}
bool switch_row(Ui & ui, Rect r, std::string_view label, bool on) {
    const bool clicked = row(ui, r, label);
    const auto s       = ui.scope(label);
    green_switch(ui, r.at_right({ 34, 20 }, kInset), on);
    return clicked;
}
void head(Ui & ui, Rect r, std::string_view title) { ui.canvas().text(r.inset(kInset, 0), title, kHead, white(kInk2)); }
void rule(Ui & ui, Rect r) { ui.canvas().fill({ r.x + kInset, r.y + 6, r.w - 2 * kInset, 0.5f }, white(kHair)); }

}  // namespace

Rect dragged_area(Rect a, int dx, int dy, Point by, Size room) {
    if (!dx && !dy) return { std::round(std::clamp(a.x + by.x, 0.f, std::max(room.w - a.w, 0.f))), std::round(std::clamp(a.y + by.y, 0.f, std::max(room.h - a.h, 0.f))), a.w, a.h };
    float x0 = a.x, y0 = a.y, x1 = a.right(), y1 = a.bottom();
    if (dx < 0) x0 = std::min(std::max(x0 + by.x, 0.f), x1 - kMinSide);
    if (dx > 0) x1 = std::max(std::min(x1 + by.x, room.w), x0 + kMinSide);
    if (dy < 0) y0 = std::min(std::max(y0 + by.y, 0.f), y1 - kMinSide);
    if (dy > 0) y1 = std::max(std::min(y1 + by.y, room.h), y0 + kMinSide);
    return { std::round(x0), std::round(y0), std::round(x1 - x0), std::round(y1 - y0) };
}

void RecordingSetup::open(uint32_t display) {
    const auto all = screens();
    const auto it  = std::ranges::find(all, display, &Screen::id);
    screen_        = display && it != all.end() ? *it : screen_at(screen_pointer());
    mode_ = Mode::area, menu_ = Menu::none, page_ = -1, area_ = {};
    if (!windows_) return;
    cameras     = cex::cameras();
    microphones = input_devices() | std::views::transform([](const InputDevice & d) { return Camera{ d.uid, d.name }; }) | std::ranges::to<std::vector>();
    window_     = std::make_unique<Window>(
        WindowOptions{ .kind = WindowOptions::Kind::overlay, .title = "Recording", .frame = screen_.frame, .clear = true, .shadow = false, .hidden_in_captures = true },
        [this](Ui & ui) { draw(ui); });
    window_->show();
}
void RecordingSetup::close() { window_.reset(); }

void RecordingSetup::finish(bool record) {
    if (record && mode_ == Mode::area && area_.empty()) return;
    std::optional<RecordingTarget> target;
    if (record) target = RecordingTarget{ .display = screen_.id, .area = mode_ == Mode::area ? area_.moved(screen_.frame.x, screen_.frame.y) : Rect{} };
    // The window runs this function, so it closes later.
    on_main([this, target, picks = record && mode_ == Mode::window, alive = alive_.weak()] {
        if (alive.expired()) return;
        close();
        picks ? choose_window() : done(target);
    });
}

void RecordingSetup::keys(Ui & ui) {
    if (ui.key(key::escape)) {
        if (page_ >= 0) page_ = -1;
        else if (menu_ != Menu::none) menu_ = Menu::none;
        else finish(false);
    }
    if (menu_ == Menu::none && ui.key(key::enter)) finish(true);
    if (mode_ == Mode::area && area_.empty() && ui.key(key::space)) mode_ = Mode::screen;
}

void RecordingSetup::draw(Ui & ui) {
    keys(ui);
    const bool waits = mode_ == Mode::area && area_.empty();
    if (mode_ == Mode::area) drag(ui), draw_area(ui);
    if (waits && !drags_) {
        const float w = 36 + width(kPrompt, kBody) + 18;
        const Rect  pill{ std::round((ui.size().w - w) / 2), std::round((ui.size().h - 40) / 2), w, 40 };
        ui.glass(pill, { .radius = 20, .tint = fade(kSmoke, 0.5f), .clear = true, .enter = 0.94f }, [&] {
            glass::symbol(ui.canvas(), Point{ pill.x + 20, pill.center().y }, "rectangle.dashed", 14, white(kInk2));
            ui.canvas().text({ pill.x + 36, pill.y, pill.w - 36, pill.h }, kPrompt, kBody, white(kInk));
        });
    }
    if (waits || drags_) return;
    const Rect card = card_frame(ui.size());
    ui.glass(card, { .radius = 28, .tint = fade(kSmoke, 0.4f), .enter = 0.94f }, [&] { draw_card(ui, card); });
    if (menu_ != Menu::none) draw_menu(ui, card);
}

// --- The area ---------------------------------------------------------------------------------------------------

void RecordingSetup::drag(Ui & ui) {
    const Touch t = ui.touch(ui.bounds(), { .label = "Area", .role = "image", .cursor = Cursor::cross });
    if (!ui.handling() || !t.press) return;
    if (ui.event().kind == Event::Kind::down) {
        if (menu_ != Menu::none) return void(menu_ = Menu::none);
        before_ = area_;
        edges_  = !area_.empty() && area_.contains(t.start) ? std::optional(std::array{ 0, 0 }) : std::nullopt;
        const auto hits = [](float start, float length, int side, float at) { return std::abs(start + length * static_cast<float>(side + 1) / 2 - at) <= kHandleHit / 2; };
        for (int dx = -1; dx <= 1 && !area_.empty(); ++dx)
            for (int dy = -1; dy <= 1; ++dy)
                if ((dx || dy) && hits(area_.x, area_.w, dx, t.start.x) && hits(area_.y, area_.h, dy, t.start.y)) edges_ = { dx, dy };
    } else if (t.dragging) {
        const auto  in = [&](Point p) { return Point{ std::round(std::clamp(p.x, 0.f, ui.size().w)), std::round(std::clamp(p.y, 0.f, ui.size().h)) }; };
        const Point a = in(t.start), b = in(t.at);
        area_  = edges_ ? dragged_area(before_, (*edges_)[0], (*edges_)[1], b - a, ui.size()) : Rect{ std::min(a.x, b.x), std::min(a.y, b.y), std::abs(b.x - a.x), std::abs(b.y - a.y) };
        drags_ = true;
        ui.redraw();
    }
    if (ui.event().kind != Event::Kind::up) return;
    if (area_.w < kMinSide || area_.h < kMinSide) area_ = before_;
    drags_ = false;
}

void RecordingSetup::draw_area(Ui & ui) {
    Canvas &    c    = ui.canvas();
    const Size  room = ui.size();
    const Rect  a    = area_;
    const float hair = 1 / c.scale();
    c.fill(Path().rect(ui.bounds()).rect(a), gray(0, 0.26f), true);
    if (a.empty()) return;
    c.border(a.inset(-1 - hair), { gray(0, 0.32f), hair });
    c.border(a.inset(-1), { white(0.95f), 1 });

    const float hint_w = width(kHint, kSmall) + 24;
    const Rect  hint{ std::round((room.w - hint_w) / 2), room.h - 38, hint_w, 24 };
    plate(c, hint, 12);
    c.text(hint, kHint, kSmall, white(0.88f), Align::center);
    for (int i = 0; i < 9; ++i)
        if (i != 4) handle(c, { a.x + a.w * static_cast<float>(i % 3) / 2, a.y + a.h * static_cast<float>(i / 3) / 2 }, 10);

    // The size and the place, and what the recording hears.
    const std::string size = std::format("{:.0f} × {:.0f}", a.w, a.h), at = std::format("{:.0f}, {:.0f}", a.x, a.y);
    const float       at_w = width(at, kBadge), w = 12 + width(size, kBadge) + 10 + at_w + 12;
    const bool        above = a.w < w + 20 && a.y >= 44;
    const Rect        tag{ std::max(std::min(a.x + 10, room.w - w - 6), 0.f), std::max(above ? a.y - 36 : a.y + 10, 0.f), w, 26 };
    plate(c, tag, 13);
    c.text(tag.inset(12, 0), size, kBadge, white(kInk));
    c.text(tag.inset(12, 0), at, kBadge, white(0.58f), Align::right);
    std::vector<std::string_view> sounds;
    if (controls_.options.microphone) sounds.push_back("mic.fill");
    if (controls_.options.system_audio) sounds.push_back("speaker.wave.2.fill");
    const float n     = static_cast<float>(sounds.size());
    const bool  below = !above && a.w < w + n * 38 + 48;  // There is no room next to the size.
    if (sounds.empty() || a.w < 68 || a.h < (below ? 80 : 48)) return;
    const float sound_w = 20 + n * 38 + (n - 1) * 8;
    const Rect  sound{ a.right() - sound_w - 10, a.y + 10 + (below ? 34 : 0), sound_w, 26 };
    plate(c, sound, 13);
    float x = sound.x + 10;
    for (const auto name : sounds) {
        glass::symbol(c, Point{ x + 6, sound.center().y }, name, 10, white(0.80f));
        VoiceMeter().draw(c, { x + 17, sound.center().y - 7, 20, 14 }, { .bars = 5, .width = 2, .still = true });
        x += 46;
    }
}

// --- The card ---------------------------------------------------------------------------------------------------

Rect RecordingSetup::card_frame(Size s) {
    if (s.w <= 760) return { std::max((s.w - kCard.w) / 2, 0.f), std::max(s.h - kCard.h - 50, 0.f), kCard.w, kCard.h };
    return { std::max(s.w - kCard.w - (s.w >= 1050 ? 306 : s.w * 0.05f), 0.f), std::max((s.h - kCard.h) / 2, 0.f), kCard.w, kCard.h };
}

void RecordingSetup::draw_card(Ui & ui, Rect card) {
    Canvas & c  = ui.canvas();
    Rect     in = card.inset(kPad);

    // What to record.
    const Rect track = in.cut_top(kButton);
    c.fill(track, white(0.08f), kButton / 2);
    constexpr std::pair<std::string_view, std::string_view> modes[] = { { "rectangle.dashed", "Area" }, { "macwindow", "Window" }, { "display", "Screen" } };
    for (size_t i = 0; i < std::size(modes); ++i) {
        const auto [mark, name] = modes[i];
        const auto    s     = ui.scope(name);
        const float   w     = (track.w - 4) / 3, text_w = width(name, kBody);
        const Rect    cell  = Rect{ track.x + 2 + w * static_cast<float>(i), track.y, w, track.h }.inset(0, 2);
        const bool    on    = mode_ == static_cast<Mode>(i);
        const Control b     = control(ui, cell, name, { .on = on, .enabled = static_cast<Mode>(i) != Mode::window || choose_window });
        const float   left  = std::round(cell.center().x - (22 + text_w) / 2);
        if (on) c.border(cell, { white(0.10f), 0.5f }, cell.h / 2);
        glass::symbol(c, Point{ left + 8, cell.center().y }, mark, 12.5f, white(on || b.touch.hover ? kInk : kInk2));
        c.text({ left + 22, cell.y, text_w + 1, cell.h }, name, kBody, white(on || b.touch.hover ? kInk : kInk2));
        if (b.clicked) mode_ = static_cast<Mode>(i), menu_ = Menu::none;
    }

    // What the recording hears and shows.
    in.cut_top(16);
    const Rect tiles = in.cut_top(64);
    const struct {
        std::string_view name, on, off;
        bool *           value;
        bool             gone;
        Menu             menu;
    } all[] = {
        { "Mic", "mic.fill", "mic.slash.fill", &controls_.options.microphone, false, Menu::microphone },
        { "Audio", "speaker.wave.2.fill", "speaker.slash.fill", &controls_.options.system_audio, false, Menu::none },
        { "Camera", "video.fill", "video.slash.fill", &controls_.camera, controls_.no_camera, Menu::camera },
        { "Clicks", "cursorarrow.rays", "cursorarrow", &controls_.options.clicks, false, Menu::none },
        { "Keys", "keyboard.fill", "keyboard", &controls_.options.shortcuts, false, Menu::none },
    };
    for (size_t i = 0; i < std::size(all); ++i) {
        const auto & t      = all[i];
        const auto   s      = ui.scope(t.name);
        const float  w      = tiles.w / static_cast<float>(std::size(all)), middle = std::round(tiles.x + w * (static_cast<float>(i) + 0.5f)), left = tiles.x + w * static_cast<float>(i);
        const bool   on     = !t.gone && *t.value, menu = t.menu != Menu::none && !t.gone, open = menu && menu_ == t.menu;
        const Touch  press  = ui.touch({ left, tiles.y, w, 42 }, { .label = t.name, .value = on ? "1" : "0", .role = "switch", .cursor = Cursor::hand, .enabled = !t.gone });
        const float  hot    = std::max(ui.animate(press.hover, 40) * 0.5f, ui.animate(press.press, 40));
        const Rect   disc{ middle - 20, tiles.y, 40, 40 };
        c.fill(disc, t.gone ? white(0.06f) : on ? mix(kBlue, kWhite, 0.14f * hot) : white(0.12f + 0.08f * hot), 20);
        glass::symbol(c, disc.center(), on ? t.on : t.off, 15, white(t.gone ? 0.30f : on ? 1 : kInk2));
        if (press.clicked) toggle(*t.value);

        const float name_w = width(t.name, kSmall), name_x = std::round(middle - name_w / 2);
        const Rect  label{ name_x - 6, tiles.y + 44, name_w + (menu ? 11 : 0) + 12, 20 };
        bool        hover = false;
        if (menu) {
            const Control b = control(ui, label, std::format("{} Options", t.name), { .on = open });
            hover           = b.touch.hover;
            glass::symbol(c, Point{ name_x + name_w + 7, label.center().y + 0.5f }, "chevron.down", 7.5f, white(open ? kInk : kInk2), Weight::bold);
            if (b.clicked) menu_ = open ? Menu::none : t.menu;
        }
        c.text({ name_x, label.y, name_w + 1, label.h }, t.name, kSmall, white(t.gone ? 0.30f : on || open || hover || !menu ? kInk : kInk2));
    }

    // Options and the button that starts the recording.
    in.cut_top(16);
    const float      options_w = 14 + width("Options", kBody) + 26;
    const Rect       options   = in.cut_left(options_w), record{ in.x + kGap, in.y, in.w - kGap, in.h };
    const auto       label     = std::format("Record {}", modes[std::to_underlying(mode_)].second);
    const Control    o         = control(ui, options, "Options", { .fill = Fill::soft, .on = menu_ == Menu::options });
    const Control    r         = control(ui, record, label, { .fill = Fill::stop });
    const float      label_w   = width(label, kStrong), left = std::round(record.center().x - (21 + label_w) / 2);
    c.text({ options.x + 14, options.y, options.w, options.h }, "Options", kBody, white(kInk));
    glass::symbol(c, Point{ options.right() - 17, options.center().y + 0.5f }, "chevron.down", 8, white(kInk2), Weight::bold);
    glass::symbol(c, Point{ left + 7, record.center().y }, "record.circle.fill", 13.5f, kWhite, Weight::semibold);
    c.text({ left + 21, record.y, label_w + 1, record.h }, label, kStrong, kWhite);
    if (o.clicked) menu_ = menu_ == Menu::options ? Menu::none : Menu::options, page_ = -1;
    if (r.clicked) finish(true);
}

// --- The menus --------------------------------------------------------------------------------------------------

void RecordingSetup::draw_menu(Ui & ui, Rect card) {
    const bool  options = menu_ == Menu::options;
    const Size  room    = ui.size();
    const float w       = options ? 282 : 244;
    float       h       = 2 * kPopPad;
    if (options && page_ < 0) {
        h += 2 * kHeadRow + 9 * kOptionRow + 2 * kRuleRow;
    } else if (options) {
        const auto      rows = 1 + std::ranges::count_if(kChoices[page_].names, [](auto n) { return !n.empty(); });
        const TextBlock hint(kChoices[page_].hint, kSmall, kWhite, w - 2 * (kPopPad + kInset), 16);
        h += static_cast<float>(rows) * kOptionRow + kRuleRow + 2 * kGap + hint.size().h;
    } else {
        h += kHeadRow + kDeviceRow * static_cast<float>(menu_ == Menu::microphone ? 2 + microphones.size() : 2 + cameras.size());
    }
    const float x = card.right() + kGap + w + kGap <= room.w ? card.right() + kGap : card.x - w - kGap >= kGap ? card.x - w - kGap : (room.w - w) / 2;
    const Rect  r{ x, std::clamp(card.y, kGap, std::max(room.h - kGap - h, kGap)), w, h };
    ui.glass(r, { .radius = kPopRadius, .tint = fade(kSmoke, 0.4f), .enter = 0.94f }, [&] { options ? draw_options(ui, r.inset(kPopPad)) : draw_devices(ui, r.inset(kPopPad)); });
}

void RecordingSetup::draw_devices(Ui & ui, Rect in) {
    const bool    camera = menu_ == Menu::camera;
    bool &        on     = camera ? controls_.camera : controls_.options.microphone;
    std::string & chosen = camera ? controls_.camera_id : controls_.options.microphone_uid;
    head(ui, in.cut_top(kHeadRow), camera ? "Camera" : "Microphone");
    const auto choice = [&](std::string_view name, bool checked, bool turn_on, const std::string & id) {
        if (!row(ui, in.cut_top(kDeviceRow), name, {}, checked ? "checkmark" : "", kInset + 21)) return;
        on = turn_on, menu_ = Menu::none;
        if (turn_on) chosen = id;
        changed();
    };
    choice(camera ? "Camera off" : "None", !on, false, {});
    choice(camera ? "Default camera" : "Same as dictation", on && chosen.empty(), true, {});
    for (const Camera & device : camera ? cameras : microphones) choice(device.name, on && chosen == device.id, true, device.id);
}

void RecordingSetup::draw_options(Ui & ui, Rect in) {
    RecordingOptions & o = controls_.options;
    if (page_ >= 0) {
        const Choice & choice = kChoices[page_];
        if (row(ui, in.cut_top(kOptionRow), choice.title, {}, "chevron.left", kInset + 21)) return void(page_ = -1);
        rule(ui, in.cut_top(kRuleRow));
        for (int i = 0; i < 4 && !choice.names[static_cast<size_t>(i)].empty(); ++i)
            if (row(ui, in.cut_top(kOptionRow), choice.names[static_cast<size_t>(i)], {}, choice.get(controls_) == i ? "checkmark" : "", kInset + 21))
                return choice.set(controls_, i), page_ = -1, changed();
        ui.canvas().text(Point{ in.x + kInset, in.y + kGap }, TextBlock(choice.hint, kSmall, white(kInk2), in.w - 2 * kInset, 16));
        return;
    }
    head(ui, in.cut_top(kHeadRow), "Video");
    if (switch_row(ui, in.cut_top(kOptionRow), "Record at 2×", !o.scale_1x)) toggle(o.scale_1x);
    for (int i = 0; const Choice & choice : kChoices) {
        if (row(ui, in.cut_top(kOptionRow), choice.title, choice.names[static_cast<size_t>(choice.get(controls_))])) page_ = i;
        ++i;
    }
    rule(ui, in.cut_top(kRuleRow));
    head(ui, in.cut_top(kHeadRow), "Recording effects");
    if (switch_row(ui, in.cut_top(kOptionRow), "Click highlights", o.clicks)) toggle(o.clicks);
    if (switch_row(ui, in.cut_top(kOptionRow), "Keyboard shortcuts", o.shortcuts)) toggle(o.shortcuts);
    rule(ui, in.cut_top(kRuleRow));
    const Rect    foot = in.inset(2);
    const float   done_w = width("Done", kStrong) + 32, reset_w = width("Restore Defaults", kLead) + 16;
    const Control reset  = control(ui, foot.at_left({ reset_w, foot.h }), "Restore Defaults", { .radius = 8 });
    const Control finish = control(ui, foot.at_right({ done_w, foot.h }), "Done", { .fill = Fill::soft, .radius = 8 });
    ui.canvas().text(reset.rect.inset(8, 0), "Restore Defaults", kLead, white(kInk2));
    ui.canvas().text(finish.rect, "Done", kStrong, white(kInk), Align::center);
    if (finish.clicked) menu_ = Menu::none;
    if (!reset.clicked) return;
    for (const Choice & choice : kChoices) choice.set(controls_, &choice == &kChoices[3] ? 1 : 0);
    o.scale_1x = o.clicks = o.shortcuts = false;
    changed();
}

}  // namespace cex
