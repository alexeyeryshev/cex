#include "labs.hpp"

#include "../base/text.hpp"

namespace cex {
using namespace ui;

namespace {

struct Row {
    std::string_view symbol, title, detail;
    bool Settings::* on;
    bool Settings::* only_with = nullptr;  // The row shows only while this setting is on.
};
constexpr Row kDictation[] = {
    { "doc.on.clipboard", "Keep on clipboard", "Leave pasted dictation on the clipboard instead of restoring it", &Settings::keep_on_clipboard },
    { "doc.on.doc", "Copy only", "Copy transcriptions to the clipboard without pasting", &Settings::copy_only },
    { "arrow.uturn.backward.square", "Return to starting app", "Bring back the app where dictation started before pasting", &Settings::return_to_app },
    { "stop.circle", "Stop tap immediately", "Skip the trailing release buffer when ending tap dictation", &Settings::toggle_stop_immediately },
    { "xmark.circle", "Cancel in any phase", "Let Escape cancel immediately without waiting 300 ms", &Settings::cancel_any_mode },
    { "tray.and.arrow.down", "Keep cancelled words", "Save partial text from cancelled dictations to History", &Settings::keep_cancelled_words },
    { "memorychip", "Unload model when idle", "Free the speech model from memory until the next dictation", &Settings::unload_idle },
    { "menubar.rectangle", "Hide menu bar icon", "Shortcuts keep working; open Cex again for Settings", &Settings::hide_menu_bar_icon },
    { "arrow.up.and.down", "HUD height", "Choose how high the dictation HUD sits above the Dock when at the bottom", &Settings::labs_hud_height },
};
constexpr Row kSpeech[] = {
    { "text.alignleft", "Spoken formatting", "Apply spoken line breaks & quotes even when Voice Commands are off", &Settings::spoken_formatting_enabled },
    { "number", "Spoken symbols", "Convert spoken slash, colon, at-sign, and similar symbols", &Settings::spoken_symbols_enabled },
    { "hand.raised", "Hands-free stop phrase", "Finish tap dictation when you say the stop phrase", &Settings::stop_phrase_enabled },
    { "text.badge.minus", "Remove filler words", "Strip standalone um, uh, er, ah, and hmm", &Settings::filler_words_enabled },
    { "chevron.left.forwardslash.chevron.right", "Tech word casing", "Normalize GitHub, macOS, TypeScript, SQLite, JSON, and more", &Settings::tech_words_enabled },
    { "text.cursor", "Strip trailing period", "Drop a lone period on single-sentence dictations", &Settings::strip_trailing_period },
    { "signature", "Append signature", "Add a short closing line to the end of each dictation", &Settings::signature_enabled },
    { "return.left", "Keep signature on same line", "Separate with a space instead of a line break", &Settings::signature_same_line, &Settings::signature_enabled },
    { "clipboard", "Clipboard phrase", "Replace a spoken phrase with the clipboard text in quotes", &Settings::clipboard_phrase_enabled },
};
constexpr Row kOther[] = {
    { "chart.bar", "History stats strip", "Show transcript count, word total, and WPM in History", &Settings::history_stats_strip },
    { "person.2.slash", "Exclude dictation from meetings", "Skip sending mic audio to an active meeting while dictating", &Settings::meeting_exclude_dictation },
    { "menubar.rectangle", "Hide meeting menu bar indicator", "Suppress the red recording icon in the menu bar", &Settings::hide_meeting_menu_bar_timer },
    { "rectangle.stack.badge.minus", "Auto-close quick access cards", "Dismiss floating capture cards after opening or copying", &Settings::screenshot_auto_close },
    { "trash", "Confirm quick access delete", "Require a second click within 4 s before trashing a card", &Settings::confirm_quick_access_delete },
};
constexpr Row kPrograms[] = {
    { "network", "Local API", "Let programs on this Mac read dictations and control Cex with a secret token", &Settings::local_api_enabled },
};
constexpr struct {
    std::string_view     title;
    std::span<const Row> rows;
} kSections[] = { { "Dictation & Clipboard", kDictation }, { "Speech & Text", kSpeech }, { "History, Meetings & Captures", kOther }, { "Other Programs", kPrograms } };

constexpr int              kMinutes[]     = { 5, 15, 30, 60 };
constexpr std::string_view kStopPhrases[] = { "stop dictation", "end dictation", "over and out", "done dictating" };

std::string clean(std::string_view text, size_t max_bytes) {
    std::string out = join(split_words(text), " ");
    std::erase_if(out, [](char c) { return static_cast<unsigned char>(c) < 32 || c == 127; });
    return std::string(trim(cut(out, max_bytes)));
}

}  // namespace

std::vector<Findable> LabsPane::findable() const {
    return { { .title = "Hide menu bar icon", .symbol = "menubar.rectangle", .keywords = "menu bar status item hide icon background" },
             { .title = "HUD height", .symbol = "arrow.up.and.down", .keywords = "dock bottom gap pill position offset lower raise" },
             { .title = "Spoken Symbols", .symbol = "number", .keywords = "speech text punctuation" },
             { .title = "Hands-free Stop Phrase", .symbol = "hand.raised", .keywords = "speech text" },
             { .title = "Local API", .symbol = "network", .keywords = "http server port token program script agent" } };
}

void LabsPane::change(Ui & ui, const std::function<void(Settings &)> & f) {
    note_.clear();
    (void) settings_.update(f);
    if (settings_->haptics) ui.haptic();
}
void LabsPane::reset() {
    signature_.editing = phrase_.editing = false;
    const auto saved = settings_.update([](Settings & s) {
        const Settings fresh;
        for (const auto & section : kSections)
            for (const Row & r : section.rows) s.*r.on = fresh.*r.on;
        s.unload_idle_minutes   = fresh.unload_idle_minutes;
        s.labs_hud_bottom_gap   = fresh.labs_hud_bottom_gap;
        s.stop_phrase_text      = fresh.stop_phrase_text;
        s.signature_text        = fresh.signature_text;
        s.clipboard_phrase_text = fresh.clipboard_phrase_text;
    });
    note_ = saved ? "Labs reset to defaults." : "Could not save default Labs settings.";
}

void LabsPane::draw(Ui & ui, Rect page) {
    const Rect header = page_header(ui, page, "Labs");
    if (ui.button(header.at_right({ Ui::button_width("Reset"), size::control_h }), "Reset")) {
        ui.focus_none();
        reset();
        if (settings_->haptics) ui.haptic();
    }
    page_body(ui, page, [&](Column & column) {
        for (const auto & section : kSections) {
            column.section(section.title);
            column.card([&](Card & c) {
                c.row_toggles = true;
                for (const Row & r : section.rows) {
                    if (r.only_with && !((*settings_).*r.only_with)) continue;
                    const auto row = ui.scope(r.title);
                    if (c.toggle({ r.symbol, r.title, r.detail }, (*settings_).*r.on)) change(ui, [&](Settings & s) { s.*r.on = !(s.*r.on); });
                    if ((*settings_).*r.on) more_rows(c, r.on);
                }
            });
        }
        if (!note_.empty()) column.note(note_, ui.theme().text2);
        column.gap(8);
    });
}

// What the user can select for a setting that is on.
void LabsPane::more_rows(Card & c, bool Settings::* on) {
    const Settings & s = *settings_;
    if (on == &Settings::unload_idle) {
        const auto now = static_cast<int>(std::ranges::find(kMinutes, s.unload_idle_minutes) - kMinutes);
        const auto i   = c.choice({ "timer", "Idle timeout", "Unload after this long without dictation" }, { "5m", "15m", "30m", "60m" }, now);
        if (i) change(c.ui, [&](Settings & to) { to.unload_idle_minutes = kMinutes[*i]; });
    }
    if (on == &Settings::labs_hud_height) gap_row(c);
    if (on == &Settings::stop_phrase_enabled) {
        const float w = std::clamp(Ui::button_width(s.stop_phrase_text), 84.f, 220.f);
        if (c.ui.button(c.plain({ "quote.bubble", "Stop phrase", "Click to cycle preset phrases" }, w).at_right({ w, size::control_h }), s.stop_phrase_text)) {
            const auto   now  = std::ranges::find_if(kStopPhrases, [&](std::string_view p) { return equal_ascii(p, trim(s.stop_phrase_text)); });
            const size_t next = now == std::end(kStopPhrases) ? 0 : static_cast<size_t>(now - kStopPhrases + 1) % std::size(kStopPhrases);
            change(c.ui, [&](Settings & to) { to.stop_phrase_text = kStopPhrases[next]; });
        }
    }
    if (on == &Settings::signature_enabled) field(c, { "pencil", "Signature text", "Single line, up to 200 bytes" }, "e.g. Thanks!", signature_, &Settings::signature_text, 200);
    if (on == &Settings::clipboard_phrase_enabled)
        field(c, { "text.quote", "Trigger phrase", "At least two words (e.g. paste clipboard)" }, "paste clipboard", phrase_, &Settings::clipboard_phrase_text, 120);
}

// A slider, its value, and two buttons for one point. The HUD follows the slider, so each step saves the setting.
void LabsPane::gap_row(Card & c) {
    constexpr float kKnob = 14, kButton = 28, kValue = 46;
    Canvas &        canvas = c.ui.canvas();
    const Theme &   t      = c.ui.theme();
    const int       gap    = settings_->labs_hud_bottom_gap;

    const float w  = std::clamp(c.area().w - 310, 96.f, 150.f) + 2 * kButton + kValue + 22;
    Rect        at = c.plain({ "dock.rectangle", "Height", "Gap above the Dock in points" }, w).at_right({ w, size::control_h });
    for (const int step : { 1, -1 }) {
        const int to = std::clamp(gap + step, 0, kMaxHudGap);
        if (c.ui.button(at.cut_right(kButton), step > 0 ? "+" : "-") && to != gap) change(c.ui, [&](Settings & s) { s.labs_hud_bottom_gap = to; });
        at.cut_right(step > 0 ? 6 : 8);
    }
    const std::string value = std::format("{} pt", gap);
    canvas.text(at.cut_right(kValue), value, { .size = size::sub, .digits = true }, t.text2, Align::right);
    at.cut_right(8);

    const Touch touch = c.ui.touch(at.inset(-4), { .label = "Height", .value = value, .role = "slider" });
    const Rect  track{ at.x + kKnob / 2, at.center().y - 2, at.w - kKnob, 4 };
    if (c.ui.handling() && touch.press) {
        const float part = std::clamp((touch.at.x - track.x) / track.w, 0.f, 1.f);
        note_.clear();
        (void) settings_.update([&](Settings & s) { s.labs_hud_bottom_gap = static_cast<int>(std::lround(part * kMaxHudGap)); });
    }
    const float done = track.w * static_cast<float>(gap) / kMaxHudGap;
    canvas.fill(track, t.well, 2);
    canvas.fill(track.at_left({ done, 4 }), t.accent, 2);
    canvas.box({ at.x + done, at.center().y - kKnob / 2, kKnob, kKnob }, t.knob, { t.card_rim }, kKnob / 2, { gray(0, 0.16f), 4, 1 });
}

void LabsPane::field(Card & c, const RowText & t, std::string_view placeholder, Draft & draft, std::string Settings::* to, size_t max_bytes) {
    if (!draft.editing) draft.text = (*settings_).*to;
    const float       w = std::clamp(c.area().w * 0.44f, 150.f, 224.f);
    const FieldResult f = c.ui.text_field(c.plain(t, w).at_right({ w, size::control_h }), draft.text, { .placeholder = placeholder, .label = t.title });
    if (f.submitted || f.cancelled || (f.focused && c.ui.key(key::tab))) c.ui.focus_none();

    const bool  is_phrase = to == &Settings::clipboard_phrase_text;
    std::string text      = clean(draft.text, max_bytes);
    if (is_phrase) text = text.empty() ? Settings().clipboard_phrase_text : lower(text);
    const bool valid = !is_phrase || count_words(text) >= 2;
    if (f.changed) note_.clear();
    if (f.changed && valid) (void) settings_.update([&](Settings & s) { s.*to = text; });
    if (std::exchange(draft.editing, f.focused) && !f.focused && !valid) note_ = "clipboard phrase must contain at least two words";
}

}  // namespace cex
