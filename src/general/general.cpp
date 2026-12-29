#include "general.hpp"

#include "../base/text.hpp"
#include "../media/media.hpp"
#include "../system/clipboard.hpp"

#include <numbers>
#include <ranges>

namespace cex {
using namespace ui;

namespace {

struct Need {
    Permission       permission;
    std::string_view title, reason;
};
constexpr Need kPermissions[] = {
    { Permission::microphone, "Microphone access needed", "Allows Cex to hear you." },
    { Permission::accessibility, "Accessibility access needed", "Required to paste into your apps." },
    { Permission::input_monitoring, "Input Monitoring access needed", "Required for the hotkey in every app." },
};
struct ChatApp {
    std::string_view id, name;
};
constexpr ChatApp kChatApps[] = {
    { "anomaly.opencode-rune", "OpenCode Rune" }, { "com.anthropic.claudefordesktop", "Claude" }, { "com.tinyspeck.slackmacgap", "Slack" },
    { "com.apple.MobileSMS", "Messages" },        { "com.mitchellh.ghostty", "Ghostty" },         { "com.apple.Terminal", "Terminal" },
};

std::string_view how_to_press(const Binding & b) {
    if (b.only_fn() && b.press != Press::hold) return "Set Globe key to Do Nothing";
    switch (b.press) {
        case Press::hold: return "Hold to talk, let go to paste";
        case Press::tap: return "Tap once to start, tap again to paste";
        case Press::hold_or_double: return "Hold to talk, or double-tap hands-free";
        case Press::double_tap: return "Double-tap to start, tap once to stop";
    }
    return {};
}
int bars(float level) { return (level > 0.03f) + (level > 0.10f) + (level > 0.22f); }

bool runs(const std::optional<Download> & d) { return d && d->phase != Download::Phase::failed; }

// A row with a quiet note before its button. Without a button, the note is at the right side.
bool noted_button(Card & c, const RowText & t, std::string_view note, Color color, std::string_view button, Tone tone) {
    const Font  font{ .size = size::caption };
    const float w = button.empty() ? 0 : Ui::button_width(button), left = button.empty() ? 0 : w + 8, nw = std::ceil(text_width(note, font)) + 1;
    const Rect  row = c.plain(t, left + nw);
    c.ui.canvas().text(Rect{ row.x, row.y, nw, row.h + 1 }, note, font, color, Align::right);
    return w > 0 && c.ui.button(row.at_right({ w, size::control_h }), button, { .tone = tone });
}

// Not all digits have the same width. With the widest digit, the text before the label starts at the same place in all rows.
float width_with_digits(std::string label, const Font & font) {
    std::ranges::replace_if(label, [](char ch) { return is_digit(ch); }, '8');
    return text_width(label, font);
}
// A model in the list: its name, and what it can do. A narrow window has room only for the name.
void describe(Ui & ui, Rect r, std::string_view name, Weight weight, const std::string & badge) {
    constexpr Font small{ .size = size::caption };
    const float    w = text_width(badge, small) + 1;
    if (!badge.empty() && r.w - w >= 158) ui.canvas().text(r.cut_right(w), badge, small, ui.theme().text3, Align::right), r.cut_right(8);
    ui.canvas().text(r, name, { .weight = weight }, ui.theme().text);
}

}  // namespace

std::string agent_prompt() {
    constexpr std::string_view kProgram = "/Applications/Cex.app/Contents/MacOS/cex", kName = "CEX", kText = R"(You can read my local Cex dictation history and meeting transcripts.
Use `CEX` for all commands.

CLI commands (read-only queries):
- `CEX history [--search QUERY]` — search or list recent dictation history
- `CEX --meetings list` — list recorded meetings
- `CEX --meetings show [ID|latest]` — read a meeting transcript
- `CEX --meetings search "<query>"` — search across meeting transcripts
- `CEX --meetings prompt [ID|latest]` — print a focused prompt for one meeting
- `CEX --help` — show all CLI commands and options

Meetings MCP server (stdio, read-only):
- Run `CEX mcp` (optional `--meetings-dir PATH`).
- Tools: list_meetings, search_transcripts, get_transcript, get_meeting_notes, get_chapters.
)";
    return std::views::split(kText, kName) | std::views::join_with(kProgram) | std::ranges::to<std::string>();
}

// --- The state ----------------------------------------------------------------------------------------------------

void GeneralPane::shown() {
    models_.refresh();
    at_login_  = actions_.starts_at_login();
    on_models_ = models_.changed.connect([this] { redraw(); });
    on_editor_ = shortcuts_.changed.connect([this] { note_ = shortcuts_.note(); });
    on_key_    = shortcuts_.on_key([this](const KeyEvent & e) { press(e); });
    if (models_.installed().empty()) open_ = List::model;
    refresh();
}
void GeneralPane::hidden() {
    open_ = List::none;
    note_.clear();
    held_ = {};
    watch_ = listener_ = nullptr;
    hex_ends_.stop();
    on_models_ = on_editor_ = on_key_ = {};
}
void GeneralPane::refresh() {
    inputs_            = actions_.microphones();
    const bool missing = !std::ranges::all_of(kPermissions, actions_.granted, &Need::permission);
    if (!missing) watch_ = nullptr;
    else if (!watch_) watch_ = actions_.watch();
    look_for_hex();
}
void GeneralPane::look_for_hex() {
    if (const auto now = actions_.hex(); std::exchange(hex_, now) != now) redraw();
    if (!hex_) hex_ends_.stop();
    else if (!hex_ends_) hex_ends_ = Timer(1s, [this] { look_for_hex(); }, 500ms);
}

std::vector<Findable> GeneralPane::findable() const {
    return {
        { .title = "Dictation Shortcut", .symbol = "keyboard", .keywords = "hotkey keybind trigger key chord push-to-talk" },
        { .title = "Shortcut Mode", .symbol = "hand.tap", .keywords = "hold tap double-tap hotkey keybind trigger" },
        { .title = "Speech Model", .symbol = "waveform", .keywords = "parakeet whisper asr transcription language download" },
        { .title = "Microphone", .symbol = "mic", .keywords = "mic input device audio bluetooth" },
        { .title = "Keep mic ready", .symbol = "mic", .keywords = "microphone idle indicator orange dot pre-roll release" },
        { .title = "Show Dock icon", .symbol = "dock.rectangle", .keywords = "dock menu bar hide icon" },
    };
}

Binding GeneralPane::stage() const {
    if (shortcuts_.recording() != Slot::dictation) return settings_->hotkey;
    return Binding::from_keys(shortcuts_.keys(), {}, settings_->hotkey.press).value_or(Binding{});
}
// The user presses or releases a key in any app. Only the keys of the shortcut are on the screen.
void GeneralPane::press(const KeyEvent & e) {
    using enum KeyEvent::Kind;
    if (e.kind != modifiers && e.kind != down && e.kind != up) return;
    const HeldKeys before = held_;
    held_.mods            = e.mods;
    if (e.kind == down) held_.key = e.key;
    if (e.kind == up && held_.key == e.key) held_.key.reset();
    const Binding shows = stage();
    if (((before.mods ^ held_.mods) & shows.mods()) || (shows.key && (before.key == shows.key) != (held_.key == shows.key))) redraw();
}
void GeneralPane::hear(float peak) {
    const int before = bars(level_);
    level_           = std::max(peak, level_ * 0.79f);
    if (bars(level_) != before) redraw();
}

void GeneralPane::change(Ui & ui, const std::function<void(Settings &)> & f) {
    if (shortcuts_.recording()) shortcuts_.stop();
    const auto saved = settings_.update(f);
    note_            = saved ? "" : "Could not save setting: " + saved.error().message;
    if (settings_->haptics) ui.haptic();
}
void GeneralPane::toggle(Card & c, const RowText & t, bool Settings::* on) {
    const auto row = c.ui.scope(t.title);
    if (c.toggle(t, (*settings_).*on)) change(c.ui, [&](Settings & s) { s.*on = !(s.*on); });
}
// The switch moves at once, and it goes back if macOS refuses the change.
Task<> GeneralPane::set_login(bool on) {
    if (std::exchange(sets_login_, true)) co_return;
    at_login_ = on;
    const auto set = actions_.set_starts_at_login;
    const auto now = actions_.starts_at_login;
    const auto keep = alive_.weak();
    co_await background();
    const auto done   = set(on);
    const bool starts = now();
    co_await main_thread();
    if (keep.expired()) co_return;
    sets_login_ = false;
    at_login_   = starts;
    note_       = done ? "" : done.error().message;
    redraw();
}

// --- The page -----------------------------------------------------------------------------------------------------

void GeneralPane::draw(Ui & ui, Rect page) {
    // The level of the microphone moves only while the user looks.
    if (!ui.key_window()) listener_ = nullptr;
    else if (!listener_) listener_ = actions_.listen([this](float peak) { hear(peak); });

    page_header(ui, page, "General");
    page_body(ui, page, [&](Column & c) {
        permissions(c);
        c.card([&](Card & card) { shortcut(card); });
        c.section("Speech & Input");
        c.card([&](Card & card) { inputs(card); });
        c.section("Preferences");
        c.card([&](Card & card) { preferences(card); });
        c.section("Output");
        c.card([&](Card & card) { output(card); });
        c.section("More Shortcuts");
        c.card([&](Card & card) { more_shortcuts(card); });
        c.section("Extra Dictation Shortcuts");
        c.card([&](Card & card) { extra_shortcuts(card); });
        c.section("Setup");
        c.card([&](Card & card) { setup(card); });
        if (!note_.empty() && !shortcuts_.recording()) c.note(note_, ui.theme().text2);
    });
    if (open_ != List::none && ui.key(key::escape)) open_ = List::none;
}

void GeneralPane::permissions(Column & c) {
    std::vector<Permission> missing;
    std::vector<Banner>     rows;
    for (Need n : kPermissions) {
        if (actions_.granted(n.permission)) continue;
        if (n.permission == Permission::accessibility && actions_.control.plus) n.title = "Permission to paste needed", n.reason = "Click +  ›  Cex  ›  Override System Protections";
        missing.push_back(n.permission);
        rows.push_back({ "exclamationmark.triangle.fill", n.title, n.reason, "Open Settings" });
    }
    if (hex_) rows.push_back({ "exclamationmark.triangle.fill", "Hex is open too", "With the same shortcut, your words come twice.", "Quit Hex" });
    if (const auto i = c.banners(rows)) static_cast<size_t>(*i) < missing.size() ? actions_.allow(missing[static_cast<size_t>(*i)]) : actions_.quit(hex_->pid);
}

void GeneralPane::shortcut(Card & c) {
    Ui &            ui   = c.ui;
    Canvas &        cv   = ui.canvas();
    const Theme &   t    = ui.theme();
    const Binding & keys = settings_->hotkey;

    Binding standard = Binding::dictation();
    standard.press   = keys.press;
    const bool recording = shortcuts_.recording() == Slot::dictation, waiting = recording && !shortcuts_.keys(), resets = recording || keys != standard;

    // The edge of the card is alive while the app waits for the new keys.
    const float on = ui.animate(recording), wave = static_cast<float>(std::cos(ui.time() * 1.2 * 2 * std::numbers::pi)), pulse = on * (0.675f - 0.325f * wave);
    if (on > 0) {
        const auto a = ui.area(c.area());
        ui.frame_after(16ms);
        cv.border(c.area(), { mix(t.card_rim, t.accent, pulse * 0.7f), pulse > 0.05f ? 1 : 0.75f }, size::card_radius);
    }

    const Rect  row = c.next(size::tall_row), reset = row.at_right({ size::icon_hit, size::icon_hit }, size::row_pad);
    const Touch at_reset = resets ? ui.touch(reset.inset(-3), { .label = recording ? "Cancel recording" : "Reset shortcut" }) : Touch{};
    const std::string says = note_.empty() ? keys.gesture() : note_;
    const Touch at_row     = ui.touch(row, { .label = "Dictation shortcut", .value = says });
    ui.hover_pill(row, at_row);
    const std::string detail = waiting         ? "Press your new shortcut  ·  Esc to cancel"
                               : recording     ? "Release to save  ·  Esc to cancel"
                               : note_.empty() ? says + "  ·  Click to change"
                                               : says;
    c.text(row, { "keyboard", "Dictation shortcut", detail }, std::max(row.w * 0.48f - 16, 120.f));

    const float right = size::row_pad + (resets ? size::icon_hit + 4 : 0);
    if (waiting) {
        const Rect pill = row.at_right({ 122, 26 }, right);
        cv.box(pill, t.well, { mix(t.card_rim, t.accent, 0.55f + pulse * 0.45f), 1 }, size::control_radius);
        cv.text(Rect{ pill.x, pill.y, pill.w, pill.h + 1 }, "Press keys…", { .size = size::micro, .weight = Weight::medium }, t.accent_ink, Align::center);
    } else draw_stage(ui, row, right, stage(), held_);
    if (resets) cv.symbol(reset.centered({ 15, 15 }), "xmark.circle.fill", size::body, at_reset.press ? t.text2 : at_reset.hover ? t.text : t.text3);
    if (at_reset.clicked && recording) shortcuts_.stop();
    else if (at_reset.clicked) shortcuts_.reset(Slot::dictation);
    else if (at_row.clicked) shortcuts_.record(Slot::dictation);

    press_row(c, Slot::dictation, keys);
    if (const Side * now = keys.single_side()) {
        constexpr Side kSides[] = { Side::left, Side::any, Side::right };
        const auto     side     = c.choice({ "arrow.left.and.right", keys.side_question() }, { "Left", "Either", "Right" }, *now == Side::left ? 0 : *now == Side::right ? 2 : 1);
        if (side) change(ui, [&](Settings & s) { *s.hotkey.single_side() = kSides[*side]; });
    }
}

void GeneralPane::press_row(Card & c, Slot slot, Binding keys) {
    const auto mode = c.choice({ "hand.tap", "Shortcut mode", how_to_press(keys) }, { "Hold", "Tap", "Hold / 2×", "2× tap" }, static_cast<int>(keys.press));
    if (!mode) return;
    keys.press = static_cast<Press>(*mode);
    change(c.ui, [&](Settings & s) { set_keys(s, slot, keys); });
}

// --- Speech and input ---------------------------------------------------------------------------------------------

// The row that opens a list. Returns its area.
Rect GeneralPane::head(Card & c, List list, const RowText & t, std::optional<Color> dot) {
    const auto  s    = c.ui.scope(t.title);
    const float top  = c.area().y + c.height();
    const bool  was  = open_ == list;
    bool        open = was;
    c.picker(t, open, dot);
    if (open != was) {
        open_ = open ? list : List::none;
        if (open) models_.refresh(), refresh();
    }
    return { c.area().x, top, c.area().w, c.area().y + c.height() - top };
}

void GeneralPane::inputs(Card & c) {
    model(c);
    const Model * selected = models_.selected();
    const auto    languages = selected ? language_choices(selected->file) : std::vector<Language>();
    if (languages.size() > 1) {
        const std::string now = shown_language(selected->file, settings_->model_lang);
        head(c, List::language, { .symbol = "globe", .title = "Language", .value = language_name(now) });
        c.expand(open_ == List::language, [&](Card & rows) {
            for (const Language & l : languages) {
                if (!rows.option(l.name, l.code == "auto" ? "" : l.code, l.code == now)) continue;
                change(c.ui, [&](Settings & s) { s.model_lang = l.code; });
                open_ = List::none;
            }
        });
    }
    microphone(c);
    submit(c);

    const auto style = std::ranges::find(kSoundStyles, settings_->sfx_preset, &SoundStyle::style);
    head(c, List::sound, { .symbol = "speaker.wave.2", .title = "Sound effects", .value = style->label });
    c.expand(open_ == List::sound, [&](Card & rows) {
        for (const SoundStyle & s : kSoundStyles) {
            if (!rows.option(s.label, s.detail, s.style == settings_->sfx_preset)) continue;
            change(c.ui, [&](Settings & to) { to.sfx_preset = s.style; });
            actions_.preview(s.style);
        }
    });
}

void GeneralPane::model(Card & c) {
    const Theme &       t         = c.ui.theme();
    const auto &        installed = models_.installed();
    const Model *       selected  = models_.selected();
    const auto &        download  = models_.current();
    // A model that left the memory because nobody dictates is still ready.
    const Speech::State state = actions_.speech() == Speech::State::empty && selected ? Speech::State::ready : actions_.speech();
    const bool          loads = runs(download) && download->id != cleanup_offer().id && (installed.empty() || state != Speech::State::ready);

    std::string value;
    Color       dot = t.warning;
    if (loads) value = progress_label(*download);
    else if (state == Speech::State::loading) value = "Loading…";
    else if (state == Speech::State::ready) value = selected ? selected->name : "Ready", dot = t.ok;
    else value = installed.empty() ? "Not installed" : "Unavailable", dot = t.danger;
    head(c, List::model, { .symbol = "waveform", .title = "Speech model", .value = value }, dot);
    if (open_ != List::model) asks_.clear();
    c.expand(open_ == List::model, [this](Card & rows) { models(rows); });
}
void GeneralPane::models(Card & c) {
    const auto &      all      = models_.installed();
    const std::string question = asks_;
    const Model *     selected = models_.selected(), * chosen = nullptr, * unwanted = nullptr;
    for (const Model & m : all) {
        const Click click = installed(c, m, &m == selected);
        if (click == Click::select) chosen = &m;
        if (click == Click::remove) unwanted = &m;
    }
    for (const ModelOffer & o : Models::offers())
        if (std::ranges::none_of(all, [&](const Model & m) { return equal_ascii(m.file, o.file); })) offer(c, o);

    // Each click ends the question, also a click on another part of the page.
    const auto event = c.ui.event().kind;
    if (!question.empty() && asks_ == question && (event == Event::Kind::up || event == Event::Kind::activate)) asks_.clear(), c.ui.redraw();

    // These change the list.
    if (chosen) {
        open_ = List::none;
        note_.clear();
        models_.select(*chosen);
        if (settings_->haptics) c.ui.haptic();
    } else if (unwanted) {
        const std::string name = unwanted->name;
        note_ = models_.remove(*unwanted, actions_.trash) ? std::format("Moved {} to Trash", name) : "Could not move model to Trash";
    }
}
// A model that nobody uses has a button at the right side. The first click asks, and the second one moves the model to the Trash.
GeneralPane::Click GeneralPane::installed(Card & c, const Model & m, bool selected) {
    Ui &              ui    = c.ui;
    Canvas &          cv    = ui.canvas();
    const Theme &     t     = ui.theme();
    const auto        s     = ui.scope(m.path);
    const std::string bytes = size_label(m.bytes), question = std::format("Delete {}?", bytes);
    constexpr Font    small{ .size = size::caption }, bold{ .size = size::caption, .weight = Weight::medium };
    const bool        unused = models_.can_remove(m) && !actions_.uses_model(m.path);
    if (!unused && asks_ == m.path) asks_.clear();
    const bool asks = asks_ == m.path;

    const Rect  row = c.next(size::picker_row);
    Rect        in  = row.inset(size::row_pad, 0);
    const Rect  button = in.at_right(!unused ? Size{} : asks ? Size{ std::ceil(text_width(question, bold)) + 12, 22 } : Size{ size::icon_hit, size::icon_hit });
    const Touch touch  = ui.touch(row, { .label = m.name, .value = selected ? "1" : "0", .role = "tab", .enabled = !ui.hovers(button) });
    ui.hover_pill(row, touch);
    const Rect mark = in.cut_left(size::row_icon).at_left({ 13, 13 }, 1);
    if (selected) cv.symbol(mark, "checkmark", size::sub, t.link(), Weight::medium);
    if (unused) in.cut_right(button.w + 8);
    Click click = touch.clicked && !asks ? Click::select : Click::none;
    if (asks) {
        const Touch yes = ui.touch(button, { .label = question });
        cv.fill(button, fade(t.danger_fill, yes.press ? 0.32f : yes.hover ? 0.24f : 0.14f), size::badge_radius);
        cv.text(button, question, bold, t.danger, Align::center);
        if (yes.clicked) click = Click::remove;
    } else {
        if (unused && ui.icon_button(button, "trash", { .tooltip = std::format("Move {} to Trash", m.name), .color = touch.hover ? t.text2 : t.text3 })) asks_ = m.path;
        cv.text(in, bytes, small, t.text3, Align::right);
        in.cut_right(width_with_digits(bytes, small) + 20);
    }
    describe(ui, in, m.name, selected ? Weight::medium : Weight::regular, model_badge(m.file, m.streams));
    return click;
}
void GeneralPane::offer(Card & c, const ModelOffer & o) {
    Ui &              ui       = c.ui;
    const Theme &     t        = ui.theme();
    const auto &      download = models_.current();
    const bool        mine = download && download->id == o.id, busy = mine && runs(download), bad = mine && !busy;
    const std::string action = busy ? progress_label(*download) + " · Cancel" : std::format("{} · {}", bad ? "Retry" : "Download", size_label(o.bytes));

    const auto  s     = ui.scope(o.id);
    const Rect  row   = c.next(size::picker_row);
    const Touch touch = ui.touch(row, { .label = o.name, .value = action });
    ui.hover_pill(row, touch);
    constexpr Font bold{ .size = size::caption, .weight = Weight::medium };
    Rect           in = row.inset(size::row_pad, 0);
    ui.canvas().symbol(in.cut_left(size::row_icon).at_left({ 13, 13 }, 1), busy ? "xmark.circle" : "arrow.down.circle", size::sub, busy ? t.warning : t.link(), Weight::medium);
    ui.canvas().text(in, action, bold, busy ? t.text2 : bad ? t.danger : t.link(), Align::right);
    in.cut_right(width_with_digits(action, bold) + 31);
    describe(ui, in, o.name, Weight::regular, model_badge(o.file, o.streams));
    if (busy && download->phase == Download::Phase::running && download->total) {
        const float part = static_cast<float>(static_cast<double>(download->done) / static_cast<double>(download->total));
        ui.canvas().fill({ row.x + size::row_pad, row.bottom() - 2.5f, (row.w - 2 * size::row_pad) * std::min(part, 1.f), 2 }, t.accent, 1);
    }
    if (bad && !download->error.empty()) ui.canvas().text(c.next(24).inset(size::row_pad + size::row_icon, 0), download->error, { .size = size::caption }, t.text2);
    if (touch.clicked) busy ? models_.cancel_download() : models_.download(o.id);
}

void GeneralPane::microphone(Card & c) {
    const InputDevice * chosen = inputs_.find(settings_->mic_uid), * standard = inputs_.find(inputs_.standard);
    const bool          follows = settings_->mic_uid.empty();
    const std::string   value   = follows && standard ? std::format("Default ({})", standard->name) : chosen ? chosen->name : "System Default";
    const Rect          row     = head(c, List::microphone, { .symbol = "mic", .title = "Microphone", .value = value });
    c.ui.level_bars({ c.value_left() - 22.5f, row.center().y - 5.5f, 11.5f, 11 }, bars(level_));
    c.expand(open_ == List::microphone, [&](Card & rows) {
        std::optional<std::string> uid;
        if (rows.option("System Default", "", !chosen)) uid = "";
        for (const InputDevice & d : inputs_.devices)
            if (rows.option(d.name, inputs_.off(d) ? "Off while the lid is closed" : d.uid == inputs_.standard ? "Default" : "", &d == chosen)) uid = d.uid;
        if (!uid) return;
        change(c.ui, [&](Settings & s) { s.mic_uid = *uid; });
        open_ = List::none;
    });
}

void GeneralPane::submit(Card & c) {
    const auto & apps  = settings_->auto_submit_apps;
    const auto   on    = [&](const ChatApp & a) { return std::ranges::any_of(apps, [&](const std::string & id) { return same_app(id, a.id); }); };
    const auto   other = [](const std::string & id) { return std::ranges::none_of(kChatApps, [&](const ChatApp & a) { return same_app(id, a.id); }); };
    const auto   known = std::ranges::count_if(kChatApps, on), all = known + std::ranges::count_if(apps, other);
    const std::string value = all == 0 ? "Off" : all == 1 && known == 1 ? std::string(std::ranges::find_if(kChatApps, on)->name) : std::format("{} apps", all);
    head(c, List::submit, { .symbol = "return", .title = "Auto-submit", .value = value });
    c.expand(open_ == List::submit, [&](Card & rows) {
        for (const ChatApp & a : kChatApps) {
            const bool is_on = on(a);
            if (!rows.option(a.name, is_on ? "Presses Return" : "", is_on, true)) continue;
            change(c.ui, [&](Settings & s) {
                if (is_on) std::erase_if(s.auto_submit_apps, [&](const std::string & id) { return same_app(id, a.id); });
                else s.auto_submit_apps.emplace_back(a.id);
            });
        }
    });
}

// --- The other cards ----------------------------------------------------------------------------------------------

void GeneralPane::preferences(Card & c) {
    c.detail_height = size::row;
    cleanup(c);
    if (c.toggle({ "arrow.up.right.square", "Launch at login" }, at_login_)) {
        start(set_login(!at_login_));
        if (settings_->haptics) c.ui.haptic();
    }
    toggle(c, { "dock.rectangle", "Show Dock icon", "Off hides the Dock icon when this window closes" }, &Settings::show_dock_icon);
    const auto audio = c.choice({ "speaker.slash", "Other audio" }, { "Off", "Duck", "Muffle", "Mute", "Pause" }, static_cast<int>(settings_->while_dictating_media));
    if (audio) change(c.ui, [&](Settings & s) { s.while_dictating_media = static_cast<OtherAudio>(*audio); });
    toggle(c, { "antenna.radiowaves.left.and.right", "Avoid Bluetooth mic" }, &Settings::avoid_bt_hfp);
    toggle(c, { "mic", "Keep mic ready", "Faster start; off hides the mic indicator when idle" }, &Settings::keep_mic_open);
    toggle(c, { "recordingtape", "Keep recordings" }, &Settings::save_audio);

    const UpdateLabels update = actions_.update();
    if (update.menu.empty()) return;
    const Theme & t     = c.ui.theme();
    const bool    ready = update.tone == UpdateLabels::accent;
    const Color   color = ready ? t.link() : update.tone == UpdateLabels::danger ? t.danger : t.text3;
    if (noted_button(c, { "arrow.triangle.2.circlepath", "Updates" }, update.note, color, update.button, ready ? Tone::accent : Tone::on_card)) actions_.press_update();
}

// A switch if the clean-up model is on this Mac, else its download.
void GeneralPane::cleanup(Card & c) {
    const Model * speech  = models_.selected();
    const auto    asked   = speech && !only_english(speech->file) ? speech_language(speech->file, settings_->model_lang) : "";
    const RowText t{ "text.badge.checkmark", "Clean up speech", asked.empty() || starts_ascii(asked, "en") ? "" : "Works only in English" };
    const Theme & th      = c.ui.theme();
    const bool    enabled = settings_->cleanup_enabled;
    if (!models_.cleanup_folder().empty()) {
        if (enabled && !actions_.cleanup_ready()) noted_button(c, t, "Warming…", th.text3, {}, Tone::on_card);
        else if (c.toggle(t, enabled)) change(c.ui, [&](Settings & s) { s.cleanup_enabled = !enabled; });
        return;
    }
    const ModelOffer & o        = cleanup_offer();
    const auto &       download = models_.current();
    const bool         mine = download && download->id == o.id, busy = mine && runs(download), bad = mine && !busy;
    const std::string  note = busy ? progress_label(*download) : bad ? "Download failed" : size_label(o.bytes);
    if (!noted_button(c, t, note, bad ? th.danger : th.text3, busy ? "Cancel" : bad ? "Retry" : "Download", Tone::on_card)) return;
    busy ? models_.cancel_download() : models_.download(o.id);
}

void GeneralPane::output(Card & c) {
    toggle(c, { "command", "Spoken commands", "Say \"new line\", \"scratch that\", or \"send\"" }, &Settings::commands_enabled);
    toggle(c, { "text.append", "Smart continuation", "Match spacing and capitalization at the cursor" }, &Settings::ax_continuation_enabled);
    toggle(c, { "eye", "Screen vocabulary", "Favor names and terms currently visible on screen" }, &Settings::screen_vocab_enabled);
    toggle(c, { "slider.horizontal.3", "App-specific modes", "Switch writing style automatically by active app" }, &Settings::app_modes_enabled);
    if (c.toggle({ "pause.circle", "Pause shortcuts", "Temporarily ignore all dictation shortcuts" }, shortcuts_.paused())) {
        shortcuts_.toggle_pause();
        if (settings_->haptics) c.ui.haptic();
    }
}

bool GeneralPane::keys_row(Card & c, Slot slot, const RowText & t, std::string_view keys, std::string_view symbol, std::string_view tooltip) {
    Ui &                   ui     = c.ui;
    const auto             s      = ui.scope(t.title);
    const bool             active = shortcuts_.recording() == slot;
    const std::string_view label  = active ? "Press shortcut…" : keys;
    const float            w      = Ui::button_width(label);
    Rect                   at     = c.plain(t, w + 4 + size::icon_hit);
    const Rect             end    = at.cut_right(size::icon_hit).centered({ size::icon_hit, size::icon_hit });
    const bool             ends   = ui.icon_button(end, symbol, { .tooltip = tooltip, .color = ui.theme().text2 });
    if (ui.button(at.at_left({ w, size::control_h }), label, { .tone = active ? Tone::on_card : Tone::plain })) shortcuts_.record(slot);
    return ends;
}

void GeneralPane::more_shortcuts(Card & c) {
    const auto row = [&](Slot slot, const RowText & t) {
        const bool set = shortcuts_.binding(slot).has_value();
        if (keys_row(c, slot, t, shortcuts_.text(slot), set ? "xmark" : "arrow.counterclockwise", set ? "Clear shortcut" : "Reset shortcut")) set ? shortcuts_.clear(slot) : shortcuts_.reset(slot);
    };
    row(Slot::paste_last, { "doc.on.clipboard", "Paste last", "Paste your most recent transcript again" });
    row(Slot::cancel, { "xmark.circle", "Cancel dictation", "Stop recording and discard what was said" });
    toggle(c, { "capslock", "Caps Lock dictation", "Use Caps Lock as a shortcut to dictate" }, &Settings::caps_lock_dictation);
    toggle(c, { "computermouse", "Middle-click dictation", "Hold the middle mouse button to dictate" }, &Settings::middle_mouse_dictation);
}

// Each of them starts a dictation, next to the main shortcut.
void GeneralPane::extra_shortcuts(Card & c) {
    const auto extra = settings_->extra_dictation_hotkeys;  // A copy, because a click changes the list.
    for (size_t i = 0; i < extra.size(); ++i) {
        const Slot        slot   = extra_slot(i);
        const std::string title  = name_of(slot);
        const auto        scope  = c.ui.scope(title);
        const std::string detail = shortcuts_.recording() == slot ? "Press a new shortcut · Esc to cancel" : extra[i].gesture();
        if (keys_row(c, slot, { "keyboard", title, detail }, extra[i].keys(), "trash", "Remove shortcut")) shortcuts_.clear(slot);
        press_row(c, slot, extra[i]);
    }
    if (extra.size() == kMaxExtraShortcuts) return;
    const Slot                 slot  = extra_slot(extra.size());
    constexpr std::string_view title = "Add dictation shortcut";
    if (shortcuts_.recording() == slot) {
        if (keys_row(c, slot, { "keyboard", title, "Press a key or modifier chord · Esc to cancel" }, {}, "xmark", "Cancel recording")) shortcuts_.stop();
    } else if (c.button({ "keyboard", title, std::format("Up to {} extra shortcuts active alongside the primary one", kMaxExtraShortcuts) }, "Add", { .symbol = "plus" })) shortcuts_.record(slot);
}

void GeneralPane::setup(Card & c) {
    constexpr ButtonOptions plain{};
    if (c.button({ "arrow.counterclockwise", "Run setup again", "Replay the first-run guide and permission checks" }, "Run setup", plain)) actions_.run_setup();
    if (c.button({ "terminal", "Agent setup", "Copy a prompt for CLI and MCP access" }, "Copy prompt", plain)) {
        clipboard::copy(agent_prompt());
        note_ = "Copied agent prompt";
        if (settings_->haptics) c.ui.haptic();
    }
    if (!actions_.can_import() || !c.button({ "square.and.arrow.down", "Import from Hex", "Copy history, settings, vocabulary, and meetings (read-only)" }, "Import", plain)) return;
    actions_.import_hex([this, alive = alive_.weak()](const std::string & note) {
        if (alive.expired()) return;
        note_ = note;
        redraw();
    });
}

}  // namespace cex
