#include "appearance.hpp"

#include "../audio/file.hpp"
#include "../base/paths.hpp"
#include "../hud/renderer.hpp"
#include "../hud/waveform.hpp"

#include <tuple>

namespace cex {
using namespace ui;

namespace {

struct Icon {
    AppIcon          icon;
    std::string_view name;
};
constexpr Icon kIcons[] = { { AppIcon::grail, "Grail" }, { AppIcon::ruby, "Ruby" }, { AppIcon::garnet, "Garnet" }, { AppIcon::capillary, "Capillary" }, { AppIcon::eclipse, "Eclipse" }, { AppIcon::classic, "Classic" } };
constexpr int  kIconCount = int(std::size(kIcons));

struct ScopeRow {
    Scope            scope;
    std::string_view name, detail;
};
constexpr ScopeRow  kScopes[]  = { { Scope::hex_pearl, "Hex Pearl", "A warm grid of pearl dots" }, { Scope::silk_braid, "Silk Braid", "Two soft braided ribbons" }, { Scope::horizon_line, "Horizon Line", "A single fine line" } };
constexpr HudMotion kMotions[] = { HudMotion::glass_sonar, HudMotion::glass_melt, HudMotion::quiet };
constexpr Rim       kRims[]    = { Rim::grail, Rim::sanguine, Rim::pearl, Rim::prism };

// The command line offers more rims than the page, so the page shows the nearest one.
constexpr Rim shown_rim(Rim r) { return r == Rim::split ? Rim::prism : r == Rim::garnet || r == Rim::flare ? Rim::sanguine : r; }

// The page shows the first choice for a value that it does not offer.
template <class T, size_t N> int place_of(const T & value, const T (&choices)[N]) {
    const auto at = std::ranges::find(choices, value);
    return at == std::end(choices) ? 0 : int(at - choices);
}

constexpr float kOpening = 2.6f;   // The page opens in the middle of a sentence,
constexpr int   kSettle  = 40;     // so these frames of 1/60 s run before the first picture.
constexpr float kAway    = 0.34f;  // Seconds without the pill, to show how it leaves and comes.

// A picture is sharp only if its pixels are pixels of the screen.
Rect on_pixels(Rect r, float scale) { return { std::round(r.x * scale) / scale, std::round(r.y * scale) / scale, r.w, r.h }; }

std::string icon_file(AppIcon icon) { return resource_path(std::format("icons/{}.png", name_of(icon))); }

}  // namespace

bool can_stream(const Models & models, const Settings & s) {
    const Model * m = models.selected();
    return m && (m->streams || models.draft(shown_language(m->file, s.model_lang)));
}
std::string_view live_words_note(const Models & models, const Settings & s) {
    constexpr std::string_view kInstall = "Live Words requires Parakeet 0.6B (English) installed. Showing the waveform for now.";
    const Model *              m        = models.selected();
    if (!m) return kInstall;
    if (m->streams) return {};
    const std::string language = shown_language(m->file, s.model_lang);
    const Model *     draft    = models.draft(language);
    if (!draft) return language == "auto" || language.starts_with("en") ? kInstall : "Live Words is unavailable for non-English with this model. Showing the waveform.";
    return language == "auto" && only_english(draft->file) && !only_english(m->file) ? "Live preview uses an English-only draft model." : "";
}

struct AppearancePane::Open {
    std::unique_ptr<hud::Renderer> renderer;  // Comes a moment after the page. Until then, the live pictures are missing.
    std::array<Image, kIconCount>  icons;     // Small.
    hud::Indicator                 pill;
    float                          clock = kOpening - kSettle / 60.f, away = 0, room = 0;  // `room` is the largest width of the pill.
    bool                           works = false;  // The stage shows the processing.
    std::vector<Rect>              moving;         // The parts of the page that move now, because the user sees them.
    size_t                         frame = 0;
    std::optional<double>          before;         // The time of the last frame,
    float                          tick = 0;       // and the seconds from the frame before it.
    hud::Loudness                  loudness;
    float                          level = 0;      // Of the microphone.
    std::shared_ptr<void>          listener;
    Image                          plate;
    std::tuple<AppIcon, Point, Color, float> plate_of;

    static Task<> load(std::weak_ptr<Open> to, std::function<void()> redraw) {
        co_await background();
        auto                          made = hud::Renderer::make();
        std::array<Image, kIconCount> small;
        for (int i = 0; i < kIconCount; ++i) small[size_t(i)] = Image::load(icon_file(kIcons[i].icon), 124);
        co_await main_thread();
        const auto o = to.lock();
        if (!o) co_return;
        if (made) o->renderer = std::move(*made);
        o->icons = std::move(small);
        redraw();
    }
};

AppearancePane::AppearancePane(SettingsStore & settings, Models & models, Hud & hud, Listen listen) : settings_(settings), models_(models), hud_(hud), listen_(std::move(listen)) {}

void AppearancePane::shown() {
    open_    = std::make_shared<Open>();
    changes_ = { hud_.preview_changed.connect([this] { redraw(); }), models_.changed.connect([this] { redraw(); }) };
    if (settings_->keep_mic_open)
        open_->listener = listen_([this](const AudioBlock & b) { open_->level = open_->loudness.step(b.rms, float(b.pcm.size()) / kSampleRate); });
    start(Open::load(open_, redraw));
}
void AppearancePane::hidden() {
    changes_ = {};
    open_.reset();
    note_.clear();
}

std::vector<Findable> AppearancePane::findable() const {
    return {
        { .title = "Waveform & Oscilloscope", .symbol = "waveform", .keywords = "pill style motion scope off hide indicator" },
        { .title = "App Icon", .symbol = "app.dashed", .keywords = "dock menu bar" },
        { .title = "Live Words", .symbol = "captions.bubble", .keywords = "preview caption" },
        { .title = "Pill position", .symbol = "rectangle.bottomthird.inset.filled", .keywords = "auto bottom top notch" },
        { .title = "Rim", .symbol = "sun.max", .keywords = "grail gold holy sanguine garnet flare pearl prism split crimson blood red glow" },
        { .title = "Theme", .symbol = "paintpalette", .keywords = "holy grail gold standard blood red skin color" },
    };
}

bool AppearancePane::words() const { return settings_->live_preview.value_or(can_stream(models_, *settings_)); }
AppearancePane::Style AppearancePane::style() const { return !settings_->hud_visible ? Style::off : words() ? Style::words : Style::waveform; }
hud::Mode             AppearancePane::mode() const { return open_->works && !words() ? hud::Mode::processing : hud::Mode::listening; }

void AppearancePane::change(Ui & ui, const std::function<void(Settings &)> & f) {
    const auto saved = settings_.update(f);
    note_            = saved ? "" : "Could not save setting: " + saved.error().message;
    if (settings_->haptics) ui.haptic();
    if (hud_.previews()) hud_.preview(mode());
}
void AppearancePane::play(Ui & ui) {
    hud_.preview(hud_.previews() ? hud::Mode::hidden : mode());
    if (settings_->haptics) ui.haptic();
}

// --- The live pill ------------------------------------------------------------------------------------------------

void AppearancePane::step(float dt) {
    Open & o = *open_;
    o.clock += dt;
    o.away -= dt;
    o.pill.look           = hud::Look::of(*settings_, style() == Style::words);
    o.pill.look.max_width = std::min(o.pill.look.max_width, o.room);
    const float level     = o.listener ? o.level : hud::demo_voice(o.clock + 0.25f);
    o.pill.step(dt, { .mode = o.away > 0 ? hud::Mode::hidden : mode(), .level = level, .text = o.pill.look.words ? hud::demo_words(o.clock) : "" }, { o.room / 2 + 24, o.pill.look.words ? 64.f : 56.f });
}

void AppearancePane::stage(Column & c) {
    constexpr float kLine = 0.75f;
    Ui &        ui   = c.ui;
    const bool  holy = ui.theme().skin == Skin::holy;
    const Color top  = rgb(holy ? 0x130d07 : 0x0e0f13), bottom = rgb(holy ? 0x0a0603 : 0x090a0d);
    Canvas &    cv   = ui.canvas();
    Open &      o    = *open_;
    const Style now  = style();
    const Rect  r    = c.next(now == Style::waveform ? 152 : 128);
    const Theme dark = make_theme(true, ui.theme().skin);
    o.room           = std::max(r.w - 48, hud::Words::kHeight);
    if (now != Style::off) o.moving.push_back(r);
    cv.border(r, { ui.theme().card_rim, kLine }, size::card_radius);
    {
        const auto inside = cv.clip(r.inset(kLine), size::card_radius - kLine);
        if (now == Style::off || !o.renderer || !cv.shows(r)) cv.fill(r, Gradient{ top, bottom });
        else {
            hud::Sketch s;
            const float y = now == Style::words ? 64 : 56;
            s.gradient({ 0, 0, r.w, r.h }, hud::ink(top), hud::ink(bottom));
            s.glow({ r.w / 2, y }, std::min(r.w * 0.44f, 270.f), 60, mode() == hud::Mode::processing ? hud::ink(holy ? 0xeec890 : 0x94b8ee, 0.036f * 0.45f) : hud::ink(holy ? 0xfff0d6 : 0xf2f7ff, 0.09f * 0.16f), 0.46f);
            s.alpha = o.pill.alpha();
            o.pill.draw(s);
            cv.image(on_pixels(r, cv.scale()), o.renderer->picture(s, r.size(), cv.scale()), 0, Fit::stretch);
        }
    }
    if (now == Style::off) {
        cv.symbol({ r.center().x - 9, r.center().y - 20, 18, 18 }, "eye.slash", 15, dark.text3);
        cv.text({ r.x + 20, r.center().y + 2, r.w - 40, 20 }, "Indicator hidden while dictating", { .size = size::sub }, dark.text2, Align::center);
    }
    if (now == Style::waveform) {
        constexpr std::string_view kStates[] = { "Listening", "Processing" };
        const auto  t = ui.themed(dark);
        const float w = Ui::segments_width(kStates);
        if (const auto i = ui.segments({ r.center().x - w / 2, r.bottom() - 36, w, 22 }, kStates, o.works)) {
            o.works = *i == 1;
            if (settings_->haptics) ui.haptic();
            if (hud_.previews()) hud_.preview(mode());
        }
    }
}

// --- The settings -------------------------------------------------------------------------------------------------

void AppearancePane::pill(Card & c) {
    constexpr std::string_view kSymbols[] = { "captions.bubble", "waveform", "eye.slash" };
    const Settings &           s          = *settings_;
    const Style                now        = style();
    if (const auto i = c.choice({ kSymbols[size_t(now)], "Style" }, { "Live Words", "Waveform", "Off" }, int(now)))
        change(c.ui, [to = Style(*i)](Settings & x) {
            x.hud_visible = to != Style::off;
            if (x.hud_visible) x.live_preview = to == Style::words;
        });
    if (now == Style::off) return;
    if (const auto i = c.choice({ "rectangle.bottomthird.inset.filled", "Position" }, { "Auto", "Bottom", "Top", "Notch" }, int(s.anchor))) change(c.ui, [&](Settings & x) { x.anchor = HudAnchor(*i); });
    if (now == Style::words) {
        if (const auto i = c.choice({ "sun.max", "Rim" }, { "Grail", "Sanguine", "Pearl", "Prism" }, place_of(shown_rim(s.live_words_rim), kRims))) change(c.ui, [&](Settings & x) { x.live_words_rim = kRims[*i]; });
        return;
    }
    if (const auto i = c.choice({ "arrow.up.and.down", "Pill height" }, { "26", "28", "30" }, (s.hud_height - 26) / 2)) change(c.ui, [&](Settings & x) { x.hud_height = 26 + 2 * *i; });
    // A click on the selected motion shows it again.
    const bool before = c.ui.took_event();
    const auto i      = c.choice({ "waveform.path.ecg", "Motion" }, { "Caustic", "Zip", "Quiet" }, place_of(s.hud_motion, kMotions));
    if (i) change(c.ui, [&](Settings & x) { x.hud_motion = kMotions[*i]; });
    if (c.ui.took_event() && !before && c.ui.event().kind != Event::Kind::down) open_->away = kAway;
}

// Each look of the waveform with its own small pill. They all move like the pill on the stage.
void AppearancePane::scopes(Card & c) {
    constexpr float kRow = size::tall_row, kScale = 0.9f, kSide = 12, kWidth = 126;  // The picture has room for the shadows.
    Ui &            ui   = c.ui;
    Canvas &        cv   = ui.canvas();
    const Theme &   t    = ui.theme();
    const auto &    wave = open_->pill.scope().state();
    hud::Sketch     sketch;
    std::array<Rect, std::size(kScopes)> rows;
    for (size_t i = 0; i < rows.size(); ++i) {
        const auto & [scope, name, detail] = kScopes[i];
        const Rect  row = rows[i] = c.next(kRow);
        const bool  on    = settings_->scope == scope;
        const Touch touch = ui.touch(row, { .label = name, .value = on ? "1" : "0", .role = "tab" });
        ui.hover_pill(row, touch);
        ui.radio({ row.x + size::row_pad + 8, row.center().y }, on, touch);
        cv.text({ row.x + 44, row.y + 10.5f, 200, 18 }, name, { .size = size::body, .weight = Weight::medium }, t.text);
        cv.text({ row.x + 44, row.y + 28.5f, 200, 15 }, detail, { .size = size::micro }, t.text2);
        if (touch.clicked && !on) change(ui, [&](Settings & x) { x.scope = scope; });

        // The pill mixes its smoke with the color behind it, so the picture needs this color too.
        const Color back = touch.press ? mix(t.row_hover, t.button_press, 0.5f) : touch.hover ? t.row_hover : t.card;
        const float y    = kRow * float(i);
        sketch.gradient({ 0, y, kWidth, kRow }, hud::ink(back), hud::ink(back));
        hud::draw_waveform(sketch, open_->pill.scope(), { .alpha = wave.opacity }, { kWidth - kSide - wave.width * kScale / 2, y + kRow / 2 }, { .scope = scope, .size = kScale });
    }
    const Rect all{ rows[0].right() - size::row_pad + kSide - kWidth, rows[0].y, kWidth, kRow * float(rows.size()) };
    open_->moving.push_back(all);
    if (!open_->renderer || !cv.shows(all)) return;
    const Image picture = open_->renderer->picture(sketch, all.size(), cv.scale());
    for (const Rect & row : rows) {
        const auto inside = cv.clip(row.inset(4), size::badge_radius);
        cv.image(on_pixels(all, cv.scale()), picture, 0, Fit::stretch);
    }
}

// --- The icon of the app ------------------------------------------------------------------------------------------

// The large icon turns to the pointer.
void AppearancePane::plate(Ui & ui, Point center) {
    Open &      o  = *open_;
    Canvas &    cv = ui.canvas();
    const Rect  r{ center.x - 224, center.y - 144, 448, 288 };
    const Point p = ui.pointer(), away{ (p.x - center.x) / 132, (p.y - center.y) / 132 };
    const float near = std::clamp(1.7f - away.x * away.x - away.y * away.y, 0.f, 1.f);
    const Point to{ 0.27f * away.x * near, 0.22f * away.y * near };
    Point &     aim = ui.state<Point>();
    if (ui.handling() && std::exchange(aim, to) != to) ui.redraw(r);
    const auto  a = ui.area(r);
    const Point turn{ ui.animate(aim.x, 28), ui.animate(aim.y, 28) };
    if (!o.renderer || !cv.shows(r)) return;
    const std::tuple now(settings_->app_icon, turn, ui.theme().page, cv.scale());
    if (!o.plate || o.plate_of != now) {
        hud::Sketch s;
        s.gradient({ 0, 0, r.w, r.h }, hud::ink(ui.theme().page), hud::ink(ui.theme().page));
        s.plate({ 0, 0, r.w, r.h }, icon_file(settings_->app_icon), 240, turn);
        o.plate = o.renderer->picture(s, r.size(), cv.scale()), o.plate_of = now;
    }
    cv.image(on_pixels(r, cv.scale()), o.plate, 0, Fit::stretch);
}

void AppearancePane::icons(Column & c) {
    Ui &               ui = c.ui;
    Canvas &           cv = ui.canvas();
    const Theme &      t  = ui.theme();
    const int          chosen = int(std::ranges::find(kIcons, settings_->app_icon, &Icon::icon) - kIcons);
    std::optional<int> next;

    c.section("App Icon");
    const Rect  r = c.next(404.5f);
    const Point center{ r.center().x, r.y + 122 };
    (void) ui.lit(r, "App Icon");  // Scrolls here for the icon in the sidebar and for the quick find.
    plate(ui, center);
    ui.title({ r.x, center.y + 128, r.w, 20 }, kIcons[chosen].name, { .align = Align::center });

    const float side = std::min(r.w, 544.f) / 2;
    for (const int by : { -1, 1 }) {
        const Rect  at{ center.x + (by < 0 ? 16 - side : side - 60), center.y - 22, 44, 44 };
        const Touch touch = ui.touch(at, { .label = by < 0 ? "Previous icon" : "Next icon" });
        cv.fill(at.inset(7), touch.press ? t.thumb : touch.hover ? t.row_hover : t.card, 15);
        cv.symbol(at.inset(13).moved(0.5f * float(by), 0), by < 0 ? "chevron.left" : "chevron.right", size::body, touch.hover ? t.text : t.text2, Weight::medium);
        if (touch.clicked || ui.key(by < 0 ? key::left : key::right)) next = (chosen + by + kIconCount) % kIconCount;
    }

    // The corners of the icon, of the ring around it, and of the ends of the tray have the same center.
    const float w = std::min(r.w, 360.f), cell = (w - 16) / float(kIconCount), size = std::min(62.f, cell * 0.96f), face = size * 412 / 512;
    const auto  corner = [&](float height) { return face * 0.225f + (height - face) / 2; };
    const Rect  tray   = Rect{ center.x, center.y + 198, 0, 0 }.centered({ w, cell + 16 });
    cv.box(tray, t.card, { t.card_rim, 0.75f }, corner(tray.h));
    for (int i = 0; i < kIconCount; ++i) {
        const Rect  at{ tray.x + 8 + cell * float(i), tray.y, cell, tray.h }, ring = at.centered({ face + 8, face + 8 });
        const Touch touch = ui.touch(at, { .label = kIcons[i].name, .value = i == chosen ? "1" : "0", .role = "tab" });
        if (i == chosen) cv.border(ring, { t.text2, 1.5f }, corner(ring.h));
        else if (touch.hover) cv.border(ring, { t.card_rim, 1 }, corner(ring.h));
        cv.image(on_pixels(at.centered({ size, size }), cv.scale()), open_->icons[size_t(i)]);
        if (touch.clicked && i != chosen) next = i;
    }
    if (!note_.empty()) cv.text({ r.x, tray.center().y + 40, r.w, 20 }, note_, { .size = size::sub }, t.text3, Align::center);
    if (next) change(ui, [&](Settings & x) { x.app_icon = kIcons[*next].icon; });
}

// --- The page -----------------------------------------------------------------------------------------------------

void AppearancePane::draw(Ui & ui, Rect page) {
    if (!open_) return;
    Open &     o       = *open_;
    const Rect bar     = page_header(ui, page, "Appearance");
    const bool playing = hud_.previews();
    if (ui.button(bar.at_right({ 88, size::control_h }), playing ? "Stop" : "Preview", { .symbol = playing ? "stop.fill" : "play.fill" }) || ui.key(key::enter) || ui.key(key::space)) play(ui);

    const Rect view{ page.x, page.y + size::header, page.w, page.h - size::header };
    o.moving.clear();
    const ScrollState & scroll = page_body(ui, page, [&](Column & c) {
        stage(c);
        c.gap(16);
        c.card([&](Card & card) { pill(card); });
        if (style() == Style::words)
            if (const auto note = live_words_note(models_, *settings_); !note.empty()) c.note(note), c.gap(1);
        if (style() == Style::waveform) c.gap(16), c.card([&](Card & card) { scopes(card); });
        c.section("Window");
        c.card([&](Card & card) {
            card.row_height = 44;
            if (const auto i = card.choice({ "paintpalette", "Theme" }, { "Holy", "Standard", "Blood" }, int(settings_->theme))) change(ui, [&](Settings & x) { x.theme = Skin(*i); });
            if (const auto i = card.choice({ "circle.lefthalf.filled", "Color mode" }, { "Dark", "Light", "System" }, int(settings_->appearance))) change(ui, [&](Settings & x) { x.appearance = Appearance(*i); });
        });
        icons(c);
    });
    if (scroll.offset > 0) ui.canvas().fill({ view.x + 1, view.y + 0.5f, view.w - 2, 12 }, Gradient{ ui.theme().page, fade(ui.theme().page, 0) });

    if (ui.handling()) return;
    // While another window is active, the pill rests as it is.
    std::erase_if(o.moving, [&](const Rect & r) { return !ui.key_window() || !r.touches(view); });
    if (!ui.drawing()) {
        const double now = ui.time();
        if (!o.before)
            for (int i = 0; i < kSettle; ++i) step(1 / 60.f);
        o.tick = float(std::clamp(now - o.before.value_or(now), 0.0, 0.05));
        if (!o.moving.empty()) step(o.tick);
        o.before = now, ++o.frame;
    }
    // One frame for two parts also draws all that is between them. A display with 120 frames has time for one part after the other.
    const size_t n = o.moving.size();
    for (size_t i = 0; i < n; ++i) {
        if (o.tick < 0.012f && i != o.frame % n) continue;
        const auto a = ui.area(o.moving[i]);
        ui.frame_after(n > 1 ? 8ms : 16ms);
    }
}

}  // namespace cex
