#include "pane.hpp"

#include "../base/files.hpp"
#include "../base/text.hpp"
#include "../window/find.hpp"
#include "preview.hpp"

namespace cex {
using namespace ui;

namespace {

constexpr float kRow = 64, kEmpty = 260;
constexpr Size  kTile{ 64, 40 };
constexpr int   kLoads = 4;  // More files at a time do not make the first rows faster.

struct Filter {
    std::string_view           label, symbol, title, detail;  // The last three show while there is nothing.
    std::optional<CaptureKind> kind;
};
constexpr Filter kFilters[] = {
    { "All", "camera.viewfinder", "No captures yet", "Screenshots, recordings, and annotations appear here.", {} },
    { "Screenshots", "photo", "No screenshots yet", "Capture an area, window, or full screen.", CaptureKind::screenshot },
    { "Recordings", "video", "No recordings yet", "Record your screen to find it here.", CaptureKind::recording },
    { "Annotations", "pencil.tip.crop.circle", "No annotations yet", "Mark up a capture to find it here.", CaptureKind::annotation },
};
bool matches(const Filter & f, const Capture & c) { return !f.kind || *f.kind == c.kind; }

struct Look {
    std::string_view word, tile, find;
    Color Theme::*   tint;
};
constexpr Look kLooks[] = {  // In the order of `CaptureKind`.
    { "Screenshot", "photo", "photo", &Theme::tile_blue },
    { "Screen recording", "play.fill", "video", &Theme::tile_indigo },
    { "Annotation", "pencil.tip", "pencil.and.outline", &Theme::tile_amber },
};
const Look & look(const Capture & c) { return kLooks[std::to_underlying(c.kind)]; }
std::string  about(const Capture & c) { return c.detail.empty() ? std::string(look(c).word) : std::format("{} · {}", look(c).word, c.detail); }

struct RowAction {
    std::string_view symbol, label;
    void (*run)(Captures &, const Capture &);
};
constexpr RowAction kActions[] = {  // From the right. The last one is only for annotations.
    { "trash", "Move to Trash", [](Captures & to, const Capture & c) { to.trash(c.path); } },
    { "folder", "Reveal in Finder", [](Captures & to, const Capture & c) { to.reveal(c.path); } },
    { "pencil", "Open", [](Captures & to, const Capture & c) { to.open(c.path); } },
    { "doc.on.doc", "Copy", [](Captures & to, const Capture & c) { to.copy(c.path); } },
    { "paperplane", "Send to Session", [](Captures & to, const Capture & c) { to.hooks.deliver(c); } },
};
constexpr const RowAction &kTrash = kActions[0], &kOpen = kActions[2], &kCopy = kActions[3];

// The value after `now` for a button that goes through a list. A value that is not in the list goes to `other`.
template <class T, size_t N> T next_of(const T (&list)[N], T now, T other) {
    const auto at = std::ranges::find(list, now) - std::begin(list);
    return at == std::ssize(list) ? other : list[static_cast<size_t>(at + 1) % N];
}

}  // namespace

CapturesPane::CapturesPane(Captures & c, ShortcutEditor & s) : captures_(c), shortcuts_(s) {
    changed_ = { c.changed.connect([this] { load(), redraw(); }), s.changed.connect([this] { note_ = shortcuts_.note(), redraw(); }),
                 c.permissions.changed.connect([this](Permission) { redraw(); }) };
}
void CapturesPane::hidden() {
    if (settings_ && shortcuts_.recording()) shortcuts_.stop();
    note_.clear(), small_.clear(), searched_.clear(), watch_.reset();
}
void CapturesPane::show_list() {
    if (shortcuts_.recording()) shortcuts_.stop();
    settings_ = false, note_.clear();
    redraw();
}

// --- The list of files --------------------------------------------------------------------------------------------

std::vector<size_t> CapturesPane::filtered() const {
    std::vector<size_t> out;
    for (size_t i = 0; i < items_.size(); ++i)
        if (matches(kFilters[filter_], items_[i])) out.push_back(i);
    return out;
}
void CapturesPane::load() {
    const std::string path = selected_ < items_.size() ? items_[selected_].path : "";
    items_ = captures_.list(), delivers_ = captures_.hooks.auto_delivery(), failed_ = captures_.hooks.failed_deliveries();
    // After a file is gone, the next one takes its place.
    if (const auto at = std::ranges::find(items_, path, &Capture::path); at != items_.end()) selected_ = static_cast<size_t>(at - items_.begin());
    filter(filter_);
}
void CapturesPane::filter(int index) {
    filter_          = index;
    const auto shown = filtered();
    if (!std::ranges::contains(shown, selected_)) selected_ = shown.empty() ? 0 : shown[0];
}

std::vector<Findable> CapturesPane::find(std::string_view query) const {
    const bool            none = trim(query).empty();  // The user opens the quick find.
    std::vector<Findable> out;
    if (none || searched_.empty()) searched_ = captures_.list();
    for (const Capture & c : searched_) {
        if (out.size() == (none ? 4 : 40)) break;
        Findable f{ .title    = c.kind == CaptureKind::annotation ? c.title : file_name(c.path),
                    .detail   = "Capture  " + about(c),
                    .symbol   = std::string(look(c).find),
                    .keywords = {},
                    .run      = [&to = captures_, path = c.path] { to.open(path); } };
        if (find_score(f, query)) out.push_back(std::move(f));
    }
    return out;
}

// --- The page -----------------------------------------------------------------------------------------------------

void CapturesPane::draw(Ui & ui, Rect page) {
    header(ui, page);
    if (captures_.allowed()) watch_.reset();
    else if (!watch_) watch_ = captures_.permissions.watch();

    const auto    part   = ui.scope(settings_ ? "settings" : kFilters[filter_].label);  // Another part starts at its top.
    ScrollState & scroll = page_body(ui, page, [&](Column & c) { settings_ ? settings(c) : list(c); });
    if (const auto to = std::exchange(show_, {})) scroll.reveal(to->first, to->second), ui.frame_after(0ms);
    if (const auto act = std::exchange(act_, {})) act();
}

void CapturesPane::header(Ui & ui, Rect page) {
    page_header(ui, page, "Captures");
    constexpr std::string_view kParts[] = { "Captures", "Settings" };
    const Rect bar = page_column({ page.x, page.y, page.w, size::header }), parts{ bar.x + ui.title_width("Captures"), bar.center().y - size::control_h / 2, Ui::segments_width(kParts), size::control_h };
    if (const auto part = ui.segments(parts, kParts, settings_)) {
        show_list();
        settings_ = *part == 1;
    }
    if (settings_) return;

    struct Button {
        std::string_view symbol, label;
        CaptureMode      mode;
    };
    constexpr Button kButtons[] = {  // From the right.
        { "record.circle", "Record", CaptureMode::record }, { "text.viewfinder", "OCR", CaptureMode::text }, { "crop", "Screenshot", CaptureMode::area },
    };
    float all = 2 * 8;
    for (const Button & b : kButtons) all += Ui::button_width(b.label, b.symbol);
    const bool words = bar.right() - parts.right() - 12 >= all;
    float      right = bar.right();
    for (const Button & b : kButtons) {
        const auto  s = ui.scope(b.label);
        const float w = words ? Ui::button_width(b.label, b.symbol) : 28;
        const Rect  r{ right - w, parts.y, w, parts.h };
        if (r.x < parts.right() + 4) break;
        if (ui.button(r, words ? b.label : "", { .symbol = b.symbol, .tooltip = words ? "" : b.label })) captures_.start(b.mode);
        right = r.x - (words ? 8 : 4);
    }
}

// The filters, and more actions at the right side.
void CapturesPane::rail(Ui & ui, Rect r) {
    Canvas &       c = ui.canvas();
    const Theme &  t = ui.theme();
    constexpr Font kFilter{ .size = size::sub, .weight = Weight::medium }, kCount{ .size = size::micro, .digits = true }, kAction{ .size = size::caption, .weight = Weight::medium };
    c.fill({ r.x, r.bottom() - 1, r.w, 1 }, t.divider);

    const float gap  = items_.empty() ? 17 : 16;
    float       left = r.x;
    for (int i = 0; const Filter & f : kFilters) {
        const auto        s     = ui.scope(f.label);
        const std::string count = items_.empty() ? "" : std::to_string(std::ranges::count_if(items_, [&](const Capture & item) { return matches(f, item); }));
        const float       label = text_width(f.label, kFilter), w = label + (count.empty() ? 0 : 5 + text_width(count, kCount));
        const bool        on    = i == filter_;
        const Touch       touch = ui.touch(Rect{ left, r.y, w, r.h }.inset(-4), { .label = f.label, .value = on ? "1" : "0", .role = "tab" });
        c.text({ left, r.y, label + 2, r.h - 2 }, f.label, kFilter, on || touch.hover ? t.text : t.text2);
        c.text({ left + label + 5, r.y, w, r.h - 2 }, count, kCount, on || touch.hover ? t.text2 : t.text3);
        if (on) c.fill({ left, r.bottom() - 2, w, 2 }, t.accent_ink, 1);
        if (touch.clicked) act_ = [this, i] { filter(i), reveals_ = true; };
        left += w + gap;
        ++i;
    }
    left -= gap;

    struct Action {
        std::string_view symbol, label;
        void (*run)(CapturesPane &);
    };
    constexpr Action kMore[] = {  // From the right.
        { "arrow.clockwise", "Refresh", [](CapturesPane & p) { p.captures_.store.refresh(), p.load(); } },
        { "pencil.tip.crop.circle", "Annotate", [](CapturesPane & p) { p.captures_.hooks.annotate(); } },
        { "display", "Screen", [](CapturesPane & p) { p.captures_.start(CaptureMode::screen); } },
        { "macwindow", "Window", [](CapturesPane & p) { p.captures_.start(CaptureMode::window); } },
    };
    const auto width = [&](const Action & a) { return &a == kMore ? size::icon_hit : 14 + text_width(a.label, kAction) + 12.5f; };
    float      all   = 6;
    for (const Action & a : kMore) all += width(a);
    const bool words = r.right() - left - 12 >= all;
    float      right = r.right();
    for (const Action & a : kMore) {
        const auto  s    = ui.scope(a.label);
        const bool  word = words && &a != kMore;
        const float w    = word ? width(a) : size::icon_hit;
        const Rect  b{ right - w, r.y + 2, w, size::icon_hit };
        if (b.x < left + 8) break;
        const Touch touch = ui.touch(b, { .label = a.label, .tooltip = word ? "" : a.label });
        if (touch.hover || touch.press) c.fill(b, touch.press ? t.button_press : t.row_hover, size::control_radius);
        const Color ink = touch.hover || touch.press ? t.text : t.text2;
        if (word) c.symbol({ b.x + 6, b.y + 6, 12, 12 }, a.symbol, 10.5f, ink), c.text({ b.x + 21, b.y, b.w - 21, b.h }, a.label, kAction, ink);
        else c.symbol(b.centered({ 13, 13 }), a.symbol, size::micro, ink);
        if (touch.clicked) a.run(*this);
        right = b.x - 2;
    }
}

void CapturesPane::list(Column & c) {
    Ui & ui = c.ui;
    c.gap(-4);
    rail(ui, c.next(30));
    c.gap(12);
    if (watch_ && c.banner("exclamationmark.triangle.fill", "Screen Recording access needed", "Needed for screenshots, OCR, and screen recordings.", "Open Settings")) captures_.request_permission();
    const float before = c.height();
    above_list(c);
    if (c.height() > before) c.gap(16);

    const auto shown = filtered();
    if (shown.empty()) {
        const Rect     r = c.next(kEmpty);
        const Filter & f = kFilters[filter_];
        ui.empty_state({ r.x, r.y, r.w, 236 }, f.symbol, f.title, f.detail);
        const float shot = Ui::button_width("Take Screenshot", "crop"), record = Ui::button_width("Record Screen", "record.circle");
        Rect        buttons = Rect{ r.x, r.y + 178, r.w, size::control_h }.centered({ shot + 8 + record, size::control_h });
        if (ui.button(buttons.cut_left(shot), "Take Screenshot", { .symbol = "crop", .tone = Tone::accent })) captures_.start(CaptureMode::area);
        if (ui.button(buttons.cut_right(record), "Record Screen", { .symbol = "record.circle" })) captures_.start(CaptureMode::record);
        return;
    }
    const float top = c.height();
    for (const size_t i : shown) row(ui, c.next(kRow), i);

    const int last = static_cast<int>(shown.size()) - 1, page = 8;
    int       at   = static_cast<int>(std::ranges::find(shown, selected_) - shown.begin());
    for (const auto & [key, by] : { std::pair(key::up, -1), { key::down, 1 }, { key::page_up, -page }, { key::page_down, page }, { key::home, -last }, { key::end, last } })
        if (ui.key(key)) at = std::clamp(at + by, 0, last), selected_ = shown[static_cast<size_t>(at)], reveals_ = true;
    if (std::exchange(reveals_, false)) show_ = { at ? top + static_cast<float>(at) * kRow : 0, top + static_cast<float>(at + 1) * kRow };
    const RowAction * const pressed = ui.key(key::enter) ? &kOpen : ui.command(key::c) ? &kCopy : ui.command(key::backspace) || ui.command(key::forward_delete) ? &kTrash : nullptr;
    if (pressed) act_ = [this, run = pressed->run, item = items_[selected_]] { run(captures_, item); };
}

void CapturesPane::row(Ui & ui, Rect r, size_t index) {
    Canvas &        c        = ui.canvas();
    const Theme &   t        = ui.theme();
    const Capture & item     = items_[index];
    const auto      s        = ui.scope(item.path);
    const Rect      pill     = r.inset(-8, 4);
    const bool      selected = index == selected_, open = selected || ui.hovers(pill);
    const size_t    count    = item.kind == CaptureKind::annotation ? 5 : 4;

    // The buttons get the press before the row.
    Touch      buttons[std::size(kActions)];
    const auto place   = [&](size_t i) { return Rect{ r.right() - 19 - static_cast<float>(i) * 24, r.y + 31, 24, 22 }; };
    const RowAction * pressed = nullptr;
    for (size_t i = 0; open && i < count; ++i)
        if ((buttons[i] = ui.touch(place(i), { .label = kActions[i].label, .tooltip = kActions[i].label })).clicked) pressed = &kActions[i];
    const std::string detail = about(item);
    const Touch       touch  = ui.touch(pill, { .label = item.title, .value = detail, .role = "row" });
    if (touch.clicked) pressed = &kOpen;
    if (pressed) {
        if (pressed != &kTrash) selected_ = index;
        act_ = [this, run = pressed->run, item] { run(captures_, item); };
    }
    if (!c.shows(pill)) return;

    if (selected) c.fill(pill, t.list_selection, 12);
    else if (touch.hover || touch.press) c.fill(pill, touch.press ? mix(t.row_hover, t.button_press, 0.5f) : t.row_hover, 12);
    tile(ui, { r.x, r.y + 12, kTile.w, kTile.h }, item);

    constexpr Font    kTitle{ .size = 13.5f, .weight = Weight::semibold }, kAge{ .size = size::caption, .digits = true };
    const std::string when = age(item.modified_ms, now_ms());
    const float       x = r.x + kTile.w + 14, y = r.y + 13, w = when.empty() ? 0 : text_width(when, kAge) + 2;
    c.text({ x, y, r.right() - (w ? w + 12 : 0) - x, 19 }, item.title, kTitle, t.text);
    c.text({ x, y + 21, (open ? place(count - 1).x - 12 : r.right()) - x, 16 }, detail, { .size = size::sub }, t.text2);
    c.text({ r.right() - w, y + 2, w, 16 }, when, kAge, selected ? t.text2 : t.text3, Align::right);
    for (size_t i = 0; open && i < count; ++i) c.symbol(place(i).centered({ 14, 14 }), kActions[i].symbol, size::caption, buttons[i].hover || buttons[i].press ? t.text : t.text2);
}

// The picture of a file. A colored tile with a symbol takes its place while there is none.
void CapturesPane::tile(Ui & ui, Rect r, const Capture & item) {
    Canvas &       c    = ui.canvas();
    const Theme &  t    = ui.theme();
    const Look &   of   = look(item);
    const Color    tint = t.*of.tint;
    const Border   rim{ ui::tint(t.card_rim, tint, 0.18f) };
    c.box(r, ui::tint(t.card, tint, 0.10f), rim, 4);
    Small &    small = small_[item.path];
    const bool movie = item.kind == CaptureKind::recording;
    if (item.kind != CaptureKind::annotation && small.modified_ms != item.modified_ms && loads_ < kLoads) {
        small.modified_ms = item.modified_ms, ++loads_;
        start(load_picture_of(item));
    }
    if (!small.image) return c.symbol(r.centered({ 18, 18 }), of.tile, size::headline, tint, Weight::medium);
    c.image(r, small.image, 4, Fit::stretch);
    c.border(r, rim, 4);
    if (!movie) return;
    c.fill(r.centered({ 20, 20 }), gray(0, 0.5f), 10);
    c.symbol(r.centered({ 9, 9 }).moved(0.5f, 0), of.tile, 9, kWhite);
}
Task<> CapturesPane::load_picture_of(Capture item) {
    const auto           alive = alive_.weak();
    const CapturePreview p     = co_await load_capture_preview(item.path, item.kind, 256);
    if (alive.expired()) co_return;
    --loads_;
    const auto at = small_.find(item.path);
    if (at == small_.end()) co_return;
    if (p.picture) at->second.image = Image::draw(kTile, 2, [&](Canvas & c) { c.image({ 0, 0, kTile.w, kTile.h }, p.picture, 0, Fit::fill); });
    redraw();
}

// --- The settings -------------------------------------------------------------------------------------------------

void CapturesPane::settings(Column & c) {
    const Settings & s   = *captures_.settings;
    const auto       tap = [&] {
        if (s.haptics) c.ui.haptic();
    };
    const auto change = [&](Fn<void(Settings &)> f) {
        const bool saved = captures_.settings.update(std::move(f)).has_value();
        note_            = saved ? "" : "Could not save capture settings";
        if (saved) tap();
    };
    const auto card = [&](std::string_view title, const Fn<void(Card &)> & rows) {
        const auto scope = c.ui.scope(title);
        c.section(title);
        c.card([&](Card & to) { to.detail_height = size::row, rows(to); });
    };
    const auto toggle = [&](Card & to, std::string_view title, bool Settings::* on) {
        const auto scope = c.ui.scope(title);
        if (to.toggle({ .title = title }, s.*on)) change([on](Settings & now) { now.*on = !(now.*on); });
    };
    const auto choice = [&]<class E>(Card & to, std::string_view title, std::initializer_list<std::string_view> names, E Settings::* value) {
        const auto scope = c.ui.scope(title);
        if (const auto i = to.choice({ .title = title }, names, std::to_underlying(s.*value))) change([value, i](Settings & now) { now.*value = static_cast<E>(*i); });
    };
    // A button that goes to the next value.
    const auto cycle = [&]<class T, size_t N>(Card & to, std::string_view title, const std::string & label, T Settings::* value, const T(&list)[N], T other) {
        const auto scope = c.ui.scope(title);
        if (to.button({ .title = title }, label, {})) change([value, next = next_of(list, s.*value, other)](Settings & now) { now.*value = next; });
    };

    c.gap(3);
    card("Screenshots", [&](Card & to) {
        constexpr int              kQuality[] = { 70, 80, 90, 100 }, kSeconds[] = { 0, 3, 5, 10 };
        constexpr Corner           kCorners[] = { Corner::top_left, Corner::top_right, Corner::bottom_right, Corner::bottom_left };
        constexpr std::string_view kWords[]   = { "Top Left", "Top Right", "Bottom Left", "Bottom Right" };  // In the order of `Corner`.
        toggle(to, "Enable captures", &Settings::capture_enabled);
        choice(to, "Image format", { "PNG", "JPEG" }, &Settings::capture_format);
        if (s.capture_format == ImageFormat::jpeg) cycle(to, "JPEG quality", std::format("{}%", s.capture_jpeg_quality), &Settings::capture_jpeg_quality, kQuality, 90);
        toggle(to, "Scale captures to 1x", &Settings::capture_scale_1x);
        toggle(to, "Copy to clipboard", &Settings::capture_copy_file);
        toggle(to, "Save to disk", &Settings::capture_save_file);
        toggle(to, "Quick-access preview", &Settings::capture_quick_access);
        cycle(to, "Preview corner", std::string(kWords[std::to_underlying(s.capture_stack_corner)]), &Settings::capture_stack_corner, kCorners, Corner::top_right);
        toggle(to, "Freeze screen", &Settings::capture_freeze_screen);
        cycle(to, "Countdown timer", s.capture_timer_seconds ? std::format("{} s", s.capture_timer_seconds) : "Off", &Settings::capture_timer_seconds, kSeconds, 3);
    });
    card("Screen Recording", [&](Card & to) {
        constexpr int kRates[] = { 24, 30, 60 }, kSides[] = { 0, 1080, 1440, 2160 };
        const int     side     = s.capture_max_resolution;
        cycle(to, "Frame rate", std::format("{} fps", s.capture_frame_rate), &Settings::capture_frame_rate, kRates, 30);
        cycle(to, "Max resolution", !side ? "Native" : side == 2160 ? "4K" : std::format("{}p", side), &Settings::capture_max_resolution, kSides, 1080);
        choice(to, "Video codec", { "H.264", "HEVC" }, &Settings::capture_record_codec);
        toggle(to, "Record microphone", &Settings::capture_record_mic);
        toggle(to, "Record system audio", &Settings::capture_record_sys_audio);
        toggle(to, "Copy recording file", &Settings::capture_record_copy_file);
        toggle(to, "Save recording file", &Settings::capture_record_save_file);
    });
    card("Capture Shortcuts", [&](Card & to) {
        constexpr std::pair<std::string_view, Slot> kSlots[] = {
            { "Area", Slot::area }, { "Window", Slot::window }, { "Screen", Slot::screen }, { "Capture text OCR", Slot::text }, { "Record screen", Slot::record }, { "Annotate screen", Slot::annotate },
        };
        for (const auto & [title, slot] : kSlots) {
            const auto        scope  = c.ui.scope(title);
            const bool        active = shortcuts_.recording() == slot, set = shortcuts_.binding(slot).has_value();
            const std::string keys   = active ? "Press shortcut…" : shortcuts_.text(slot);
            const float       w      = Ui::button_width(keys);
            Rect              at     = to.plain({ .title = title }, w + (set ? 4 + size::icon_hit : 0));
            const Rect        row{ to.area().x, at.y, to.area().w, at.h };
            const bool        clears = set && c.ui.icon_button(at.cut_right(size::icon_hit).centered({ size::icon_hit, size::icon_hit }), "xmark", { .tooltip = "Clear shortcut" });
            const bool        press  = c.ui.button(at.at_left({ w, size::control_h }), keys, { .tone = active ? Tone::on_card : Tone::plain });
            if (clears) shortcuts_.clear(slot);
            else if (press || c.ui.touch(row, { .label = title, .value = keys }).clicked) shortcuts_.record(slot);
        }
    });
    card("Storage & Router", [&](Card & to) {
        if (to.button({ .title = "Save folder", .detail = one_line(captures_.store.root(), 42) }, "Reveal", { .symbol = "folder" })) captures_.reveal_folder();
        if (to.toggle({ .title = "Auto-deliver annotations" }, delivers_)) tap(), act_ = [this] { captures_.hooks.set_auto_delivery(!delivers_), load(); };
        if (to.button({ .title = "Failed deliveries", .detail = std::format("{} queued", failed_) }, "Retry", { .symbol = "arrow.clockwise" }))
            tap(), act_ = [this] { captures_.hooks.retry_deliveries(), load(); };
    });
    if (!note_.empty() && !shortcuts_.recording()) c.note(note_, c.ui.theme().text2);
}

}  // namespace cex
