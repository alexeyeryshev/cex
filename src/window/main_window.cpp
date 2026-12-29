#include "main_window.hpp"

#include "../base/async.hpp"
#include "../base/paths.hpp"

namespace cex {
using namespace ui;

namespace {
constexpr Font     kSmall{ .size = size::micro, .weight = Weight::medium };
constexpr auto     kCredit = "https://github.com/anomalyco/hex";

const TabInfo & info(Tab tab) { return kTabs[static_cast<size_t>(tab)]; }
}  // namespace

MainView::MainView(SettingsStore & settings, ShortcutEditor & shortcuts, const MainActions & actions, const Pages & pages)
    : settings_(settings), shortcuts_(shortcuts), actions_(actions), make_(pages) {}
MainView::~MainView() {
    if (const auto & pane = pages_[static_cast<size_t>(tab_)].pane; pane && visit_) pane->hidden();
}

MainView::Page & MainView::page(Tab tab) {
    const auto i = static_cast<size_t>(tab);
    Page &     p = pages_[i];
    if (!p.pane && make_[i]) {
        p.pane         = make_[i]();
        p.pane->redraw = [this] { redraw(); };
    }
    return p;
}
void MainView::open(Ui & ui, Tab tab, std::string_view row) {
    if (tab != tab_ || !visit_) {
        if (const auto & old = page(tab_).pane; old && visit_) old->hidden();
        tab_ = tab;
        ++visit_;  // The page starts at its top, and nothing moves.
        ui.focus_none();
        page(tab).opened = true;
        if (const auto & pane = page(tab).pane) pane->shown();
    }
    if (shortcuts_.recording()) shortcuts_.stop();
    filter_.reset();
    close_find();
    if (!row.empty()) {
        ui.reveal(row);
        if (const auto & pane = page(tab).pane) pane->reveal(row);
    }
    redraw();
}

void MainView::refresh() {
    if (const auto & pane = page(tab_).pane) pane->refresh();
    redraw();
}
void MainView::say(std::string note) {
    note_ = std::move(note), note_end_ = 0;
    redraw();
}

void MainView::draw(Ui & ui) {
    if (ui.handling()) {
        const Event & e = ui.event();
        if (shortcuts_.takes(e) || command(ui, e)) ui.take_event();
        if (shortcuts_.recording()) ui.focus_none();
        if (e.kind == Event::Kind::move || e.kind == Event::Kind::drop) {
            const bool over = e.kind == Event::Kind::move && !e.files.empty() && actions_.transcribe;
            if (std::exchange(dropping_, over) != over) ui.redraw();
        }
    }
    const Theme & t    = ui.theme();
    const Rect    area = page_area(ui.size());
    ui.canvas().fill(ui.bounds(), t.window);
    ui.canvas().fill(area, t.page, size::body_radius);
    if (t.skin == Skin::holy) grail_.draw(ui, area);
    {
        const auto visit = ui.scope(visit_);
        if (const auto & pane = page(tab_).pane) pane->draw(ui, area);
        else page_header(ui, area, info(tab_).title);
    }
    if (t.skin != Skin::holy) ui.canvas().border(area, { t.divider, 0.5f }, size::body_radius);
    show_note(ui, area);
    sidebar(ui);
    footer(ui);
    // The page gets these keys first: a list has its own search, and Escape closes the open part of a page.
    if (ui.command(key::f)) open_find(ui);
    if (ui.key(key::escape)) close();

    if (dropping_ || (ui.handling() && ui.event().kind == Event::Kind::drop)) return drop_area(ui);
    if (filter_ && shortcut_sheet(ui, *settings_, shortcuts_, *filter_)) show_shortcuts(ui, false);
    if (!find_) return;
    switch (find_->draw(ui)) {
        case FindSheet::Result::open: return;
        case FindSheet::Result::closed: ui.focus_none(); return close_find();
        case FindSheet::Result::chosen: {
            const FindRow row = find_->hits[static_cast<size_t>(find_->selected)];
            ui.focus_none();
            if (!row.item.run || row.item.open_page) open(ui, row.tab, row.item.run ? "" : row.item.title);
            if (row.item.run) row.item.run();
            return close_find();
        }
    }
}

// The window gets its commands before the page.
bool MainView::command(Ui & ui, const Event & e) {
    if (e.kind != Event::Kind::key || e.repeat || !(e.mods & mod::cmd) || e.mods & (mod::opt | mod::ctrl)) return false;
    if (e.key == key::slash) return show_shortcuts(ui, !filter_), true;
    if (e.mods & mod::shift) return false;
    if (e.key == key::w) return close(), true;
    if (e.key == key::comma) return open(ui, Tab::general), true;
    if (e.key == key::k) return find_ ? (ui.focus_none(), close_find()) : open_find(ui), true;
    const auto digit = std::ranges::find(key::digits, e.key) - key::digits;
    if (digit < 1 || digit > std::ssize(kTabs)) return false;
    return open(ui, static_cast<Tab>(digit - 1)), true;
}

// --- The sheets -------------------------------------------------------------------------------------------------

void MainView::show_shortcuts(Ui & ui, bool show) {
    ui.redraw();  // A new sheet changes the whole window.
    ui.focus_none();
    close_find();
    if (shortcuts_.recording()) shortcuts_.stop();
    filter_ = show ? std::optional<std::string>("") : std::nullopt;
}

std::vector<Findable> MainView::window_actions() {
    std::vector<Findable> out;
    const auto            add = [&](std::string_view title, std::string_view symbol, std::string_view keywords, const std::function<void()> & run) {
        if (run) out.push_back({ std::string(title), "Action", std::string(symbol), std::string(keywords), run });
    };
    add("Capture Area Screenshot", "camera", "screenshot", actions_.capture_area);
    add("Capture Window Screenshot", "macwindow", "screenshot", actions_.capture_window);
    add("Record Screen", "record.circle", "video", actions_.record_screen);
    add("Copy Text from Screen (OCR)", "text.viewfinder", "ocr", actions_.copy_text);
    add("Annotate Screen", "pencil.tip.crop.circle", "sketch voice", actions_.annotate);
    add("Open Paste Last Picker", "doc.on.clipboard", "paste", actions_.open_paste_picker);
    add("Switch Light / Dark Appearance", "sun.max", "theme dark light", [this] {
        const bool dark = make_theme(*settings_, system_is_dark()).dark;
        (void) settings_.update([&](Settings & s) { s.appearance = dark ? Appearance::light : Appearance::dark; });
    });
    out.push_back({ "Keyboard Shortcuts", "Action  ⌘/", "keyboard", "hotkey hotkeys keybinds cheatsheet", [this] { filter_.emplace(); } });
    if (actions_.can_import && actions_.can_import()) add("Import from Hex", "square.and.arrow.down", "migrate history settings vocabulary meetings captures routing", actions_.import_hex);
    return out;
}
void MainView::open_find(Ui & ui) {
    show_shortcuts(ui, false);
    find_ = FindSheet{ .rows = {}, .data = [this](std::string_view query, std::vector<FindRow> & out) {
        for (const TabInfo & t : kTabs)
            if (const auto & pane = page(t.tab).pane)
                for (Findable & f : pane->find(query)) out.push_back({ std::move(f), t.tab, 2 });
    } };
    for (const TabInfo & t : kTabs)
        find_->rows.push_back({ { std::string(t.title), std::format("Pane  ⌘{}", static_cast<int>(t.tab) + 1), std::string(t.symbol), std::string(t.keywords), [] {}, true }, t.tab, 4 });
    for (const TabInfo & t : kTabs) {
        if (!page(t.tab).pane) continue;
        for (Findable & f : page(t.tab).pane->findable()) {
            if (f.detail.empty()) f.detail = f.run ? "Action" : t.title;
            find_->rows.push_back({ std::move(f), t.tab });
        }
    }
    for (Findable & f : window_actions()) find_->rows.push_back({ std::move(f) });
    find_->search();
}
void MainView::close_find() {
    find_.reset();
    for (Page & p : pages_)
        if (!p.opened) p.pane.reset();
}

// --- The sidebar ------------------------------------------------------------------------------------------------

void MainView::sidebar(Ui & ui) {
    const Theme & t = ui.theme();
    Canvas &      c = ui.canvas();
    const Rect    pill{ 8, 46, 180, 30 };
    const Touch   search = ui.touch(pill, { .label = "Search settings" });
    c.box(pill, search.hover ? t.card : t.page, { search.hover ? t.card_rim : t.divider, 0.5f }, 7);
    c.symbol({ pill.x + 9, pill.y + 9, 12, 12 }, "magnifyingglass", 11, t.text2, Weight::medium);
    c.text({ pill.x + 27, pill.y, 110, pill.h + 1 }, "Search settings", { .size = size::sub }, t.text2);
    c.text({ pill.x + 8, pill.y, pill.w - 16, pill.h + 1 }, "⌘K", kSmall, t.text3, Align::right);
    if (search.clicked) open_find(ui);

    float y = 86;
    for (const TabInfo & i : kTabs) {
        const Rect  row{ 8, y, 180, 34 };
        const bool  on    = i.tab == tab_;
        const Touch touch = ui.touch(row, { .label = i.title, .value = on ? "1" : "0", .role = "tab" });
        if (on || touch.hover) c.fill(row.inset(0, 1), on ? t.sidebar_selection : t.row_hover, 7);
        c.symbol({ row.x + 8, row.y + 8, 18, 18 }, i.symbol, 13, on ? t.accent_ink : touch.hover ? t.text : t.text3, Weight::medium);
        c.text({ row.x + 34, row.y, row.w - 42, row.h + 1 }, i.title, { .weight = on ? Weight::semibold : Weight::regular }, on || touch.hover ? t.text : t.text2);
        if (touch.clicked) open(ui, i.tab);
        y += row.h;
    }
}
void MainView::footer(Ui & ui) {
    const Theme & t = ui.theme();
    Canvas &      c = ui.canvas();
    const float   h = ui.size().h;
    const Rect    mark{ 12, h - 90, 40, 40 }, keys{ 8, mark.y - 42, 180, 28 };
    const Touch   sheet = ui.touch(keys, { .label = "Shortcuts" });
    if (sheet.hover) c.fill(keys, t.row_hover, 7);
    c.symbol({ keys.x + 8, keys.y + 5, 18, 18 }, "keyboard", 13, sheet.hover ? t.text : t.text3, Weight::medium);
    c.text({ keys.x + 34, keys.y, 100, keys.h + 1 }, "Shortcuts", { .size = size::sub }, sheet.hover ? t.text : t.text2);
    c.text({ keys.x + 8, keys.y, keys.w - 16, keys.h + 1 }, "⌘/", kSmall, t.text3, Align::right);
    if (sheet.clicked) show_shortcuts(ui, true);
    c.hairline(8, mark.y - 8, 180, t.divider);

    if (const AppIcon chosen = settings_->app_icon; icon_of_ != chosen) {
        icon_of_ = chosen;
        icon_    = Image::load(resource_path(std::format("icons/{}.png", name_of(chosen))), 80);
    }
    if (ui.touch(mark, { .label = "App Icon" }).clicked) open(ui, Tab::appearance, "App Icon");
    c.image(mark, icon_);
    c.text({ 16, h - 48, 172, 21 }, std::format("Cex  {}", actions_.version), kSmall, t.text2);

    constexpr Font font{ .size = size::micro }, bold{ .size = size::micro, .weight = Weight::semibold };
    const float    first = text_width("Based on ", font);
    const Rect     link{ 12, h - 32, first + text_width("Hex 4", bold) + 12, 20 };
    const Touch    touch = ui.touch(link, { .label = "Based on Hex 4", .role = "link" });
    if (touch.hover) c.fill(link, t.row_hover, size::badge_radius);
    c.text({ 16, link.y, first + 4, 21 }, "Based on ", font, touch.hover ? t.text2 : t.text3);
    c.text({ 16 + first, link.y, link.w, 21 }, "Hex 4", bold, touch.hover ? t.text2 : t.text3);
    if (touch.clicked && actions_.open_url) actions_.open_url(kCredit);
}

void MainView::drop_area(Ui & ui) {
    ui.overlay(ui.bounds(), [&] {
        const Theme & t = ui.theme();
        Canvas &      c = ui.canvas();
        const Rect    card = ui.bounds().centered({ std::clamp(ui.size().w - 80, 220.f, 340.f), 112 });
        c.fill(ui.bounds(), fade(t.page, t.dark ? 0.47f : 0.85f));
        c.box(card, fade(t.page, 0.96f), { t.accent_ink, 1.5f }, size::card_radius);
        c.symbol({ card.center().x - 14, card.y + 20, 28, 28 }, "waveform.badge.plus", 24, t.accent_ink, Weight::medium);
        c.text({ card.x, card.y + 54, card.w, 20 }, "Drop audio to transcribe", { .weight = Weight::medium }, t.text, Align::center);
        c.text({ card.x, card.y + 74, card.w, 20 }, "WAV, MP3, M4A, AAC, FLAC, CAF, AIFF, MP4, MOV", { .size = size::sub }, t.text2, Align::center);
        if (auto files = ui.dropped(ui.bounds()); !files.empty() && actions_.transcribe) actions_.transcribe(std::move(files));
    });
}

// The note covers a part of the page, but it takes no clicks.
void MainView::show_note(Ui & ui, Rect page) {
    if (note_end_ == 0 && !ui.handling()) note_end_ = ui.time() + 4;
    constexpr Font font{ .size = size::sub, .weight = Weight::medium };
    const double   left = note_.empty() ? 0 : note_end_ - ui.time();
    const float    w    = std::min(std::ceil(text_width(note_, font)) + 28, page.w - 2 * size::page_pad);
    Rect           r{ std::round(page.center().x - w / 2), page.bottom() - 46, w, 30 };
    const Rect     around = r.inset(-24);
    const auto     area   = ui.area(around);
    const float    shown  = ui.animate(left > 0);
    if (left > 0) ui.frame_after(std::chrono::milliseconds(static_cast<int>(left * 1000) + 1));
    if (note_.empty() || shown <= 0) return;

    if (!still) r.y += 8 * (1 - shown);
    ui.touch(r, { .label = note_, .role = "text", .enabled = false });  // Only for VoiceOver.
    const Theme & t     = ui.theme();
    Canvas &      c     = ui.canvas();
    const auto    clip  = c.clip(around);
    const auto    group = c.alpha(shown);
    c.box(r, t.card, { t.sheet_rim, 0.5f }, r.h / 2, { t.sheet_shadow, 12, 4 });
    c.text({ r.x + 14, r.y, r.w - 28, r.h + 1 }, note_, font, t.text, Align::center);
}

// --- The window -------------------------------------------------------------------------------------------------

struct MainWindow::Open {
    MainWindow & owner;
    MainView     view{ owner.settings_, owner.shortcuts_, owner.actions_, owner.pages_ };
    Window       window{ { .title = "Cex", .min_size = { 660, 560 }, .autosave = "main" }, [this](Ui & ui) { view.draw(ui); } };
    Subscription on_close, on_key, on_shortcuts, on_recorded;
    std::array<Subscription, 2> on_theme = follow_theme(owner.settings_, [this](const Theme & t) { window.set_theme(t); });

    explicit Open(MainWindow & o) : owner(o) {
        view.redraw  = [this] { window.redraw(); };
        view.close   = [this] { owner.close(); };
        on_close     = window.closed.connect([this] { owner.close(); });
        on_shortcuts = owner.shortcuts_.changed.connect([this] { window.redraw(); });
        on_recorded  = owner.shortcuts_.recorded.connect([this](Slot) {
            if (owner.settings_->haptics) window.ui().haptic();
        });
        // Another window has the keyboard now.
        on_key = window.key_changed.connect([this] {
            if (window.key()) return;
            window.ui().focus_none();
            if (owner.shortcuts_.recording()) owner.shortcuts_.stop();
        });
    }
};

MainWindow::MainWindow(SettingsStore & settings, ShortcutEditor & shortcuts, MainActions actions) : settings_(settings), shortcuts_(shortcuts), actions_(std::move(actions)) {}
MainWindow::~MainWindow() = default;

void MainWindow::open(std::optional<Tab> tab, std::string_view row) {
    const bool fresh = !open_;
    if (fresh) {
        opening();
        open_ = std::make_unique<Open>(*this);
    }
    if (fresh || tab) open_->view.open(open_->window.ui(), tab.value_or(Tab::general), row);
    open_->window.show();
}
void MainWindow::close() {
    if (!open_) return;
    if (shortcuts_.recording()) shortcuts_.stop();
    // The view can run now, so it ends after this event.
    on_main([this, old = std::move(open_), alive = alive_.weak()]() mutable {
        old.reset();
        drop_drawing_caches();
        if (!alive.expired()) closed();
    });
}
void MainWindow::refresh() {
    if (open_) open_->view.refresh();
}
void MainWindow::say(std::string note) {
    if (!open_) return;
    open_->view.still = reduce_motion();
    open_->view.say(std::move(note));
}
std::optional<Tab> MainWindow::tab() const { return open_ ? std::optional(open_->view.tab()) : std::nullopt; }

}  // namespace cex
