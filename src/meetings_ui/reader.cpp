// The selected meeting: its facts and actions stay at the top, and the transcript scrolls below them.
#include "meetings_pane.hpp"
#include "parts.hpp"

namespace cex {
using namespace ui;

namespace {

constexpr Font  kSub{ .size = size::sub }, kHeading{ .size = size::control, .weight = Weight::medium }, kPill{ .size = size::caption, .weight = Weight::medium };
constexpr float kBar = 26, kIcon = 22;

struct Pill {
    std::string_view text;
    Color            fill, ink;
};
Pill pill_of(MeetingStatus s, const Theme & t) {
    switch (s) {
        case MeetingStatus::starting:
        case MeetingStatus::recording: return { "Recording", fade(t.danger_fill, t.dark ? 0.26f : 0.12f), t.danger };
        case MeetingStatus::transcribing: return { "Transcribing", fade(t.accent, t.dark ? 0.2f : 0.12f), t.accent_ink };
        case MeetingStatus::failed: return { "Failed", fade(t.danger_fill, t.dark ? 0.22f : 0.12f), t.danger };
        case MeetingStatus::interrupted: return { "Interrupted", t.well, t.text2 };
        case MeetingStatus::complete: break;
    }
    return {};
}
std::string_view heading_of(MeetingStatus s) {
    switch (s) {
        case MeetingStatus::starting:
        case MeetingStatus::recording: return "Live transcript";
        case MeetingStatus::transcribing: return "Draft transcript";
        case MeetingStatus::interrupted:
        case MeetingStatus::failed: return "Recovered draft";
        case MeetingStatus::complete: break;
    }
    return "Transcript";
}
std::string_view no_turns(const Meeting & m) {
    if (m.status == MeetingStatus::transcribing) return "Finishing transcript…";
    if (m.in_progress) return "Listening for speech…";
    return m.status == MeetingStatus::failed ? "No recoverable transcript is available." : "No speech was transcribed.";
}

}  // namespace

ScrollState * MeetingsPane::reader(Ui & ui, Rect r) {
    const Theme & t = ui.theme();
    if (!shown_) {
        const bool  search = !trim(query_).empty();
        const float y      = r.y + r.h * 0.42f;
        ui.canvas().symbol({ r.center().x - 12, y - 30, 24, 24 }, search ? "magnifyingglass" : "person.2.wave.2", 18, t.text3);
        ui.canvas().text({ r.x, y, r.w, 16 }, search ? "No meetings match" : "Select a meeting", kSub, t.text3, Align::center);
        return nullptr;
    }
    Rect bar = r.cut_top(kBar);
    if (!title_ && !confirm_) bar = icons(ui, bar);
    facts(ui, bar);
    if (confirm_) {
        r.cut_top(8);
        question(ui, r.cut_top(size::control_h));
    }
    r.cut_top(6);
    const auto    visit  = ui.scope(visit_);
    ScrollState & scroll = ui.scroll_area({ r.x - 2, r.y, r.w + 14, r.h }, [&](Rect a) { return 8 + document(ui, { r.x, a.y + 8, r.w, 0 }, r) + 16; });
    transcript_.hold(scroll);
    return &scroll;
}
// Here everything scrolls, and a button goes back to the list.
ScrollState * MeetingsPane::narrow_reader(Ui & ui, Rect page, Rect r) {
    const Rect    view{ page.x + 1, r.y - 2, page.w - 2, page.bottom() + 1 - r.y };
    const auto    visit  = ui.scope(visit_);
    ScrollState & scroll = ui.scroll_area(view, [&](Rect a) {
        const Rect  bar{ r.x, a.y + 2, r.w, kBar };
        const float top = bar.y + (confirm_ ? 96 : 64);
        if (ui.button(bar.at_left({ Ui::button_width("All", "chevron.left"), 22 }), "All", { .symbol = "chevron.left" })) pushed_ = false;
        if (!title_ && !confirm_) icons(ui, bar);
        facts(ui, { r.x, bar.y + 34, r.w, 20 });
        if (confirm_) question(ui, { r.x, bar.y + 60, r.w, size::control_h });
        return top + document(ui, { r.x, top, r.w, 0 }, view) + 32 - a.y;
    });
    transcript_.hold(scroll);
    return &scroll;
}

// From the right to the left. Returns the rest of the bar.
Rect MeetingsPane::icons(Ui & ui, Rect bar) {
    const Theme &   t    = ui.theme();
    const Meeting & m    = *shown_;
    const auto      icon = [&](std::string_view symbol, std::string_view label, bool done = false, Here here = {}) {
        return ghost_button(ui, bar.cut_right(kIcon).centered({ kIcon, kIcon }), done ? "checkmark" : symbol, label, done ? t.ok : t.text2, here);
    };
    if (!m.in_progress && icon("trash", "Move to Trash")) confirm_ = true;
    if (icon("folder", "Show in Finder")) show_file(m);
    if (!m.in_progress && icon("pencil", "Rename")) title_ = m.shown_title(), take_keys_ = true;
    if (icon("terminal", "Copy Agent Prompt", copied(m.id, Copy::prompt))) copy(m, Copy::prompt);
    if (icon("doc.on.doc", "Copy Markdown", copied(m.id, Copy::document))) copy(m, Copy::document);
    bar.cut_right(10);
    return bar;
}

void MeetingsPane::facts(Ui & ui, Rect r) {
    const Theme &   t = ui.theme();
    Canvas &        c = ui.canvas();
    const Meeting & m = *shown_;
    if (const Pill p = pill_of(m.status, t); !p.text.empty()) {
        const float w   = text_width(p.text, kPill);
        Rect        box = r.cut_left(w + 26).centered({ w + 26, 20 });
        c.fill(box, p.fill, 10);
        box.cut_left(8);
        c.fill(box.at_left({ 5, 5 }), p.ink, 2.5f);
        box.cut_left(10);
        c.text(box, p.text, kPill, m.status == MeetingStatus::recording && t.dark ? t.text : p.ink);
        r.cut_left(8);
    }
    app_tile(ui, r.cut_left(15).centered({ 15, 15 }), 3.5f, m.app, false);
    r.cut_left(6);

    // A narrow window drops full facts. The header shows the time of a recording, so its length goes first.
    const int64_t     now = actions_.now_ms();
    const auto        app = trim(m.app);
    const std::string day = day_label(m, now), clock = clock_label(m.created_at_ms, m.utc_offset()), length = length_label(m.length_ms(now));
    std::string       line = dotted({ app, day, clock, length });
    if (text_width(line, kSub) > r.w) line = dotted({ app, day, m.in_progress ? clock : length });
    if (text_width(line, kSub) > r.w) line = dotted({ app, day });
    c.text(r.moved(0, 0.5f), line, kSub, t.text2);
}

void MeetingsPane::question(Ui & ui, Rect r) {
    const std::string_view label = shown_->export_path.empty() ? "Trash recording" : "Trash recording & Markdown";
    const bool             yes   = ui.button(r.cut_left(Ui::button_width(label) + 4), label, { .tone = Tone::danger });
    r.cut_left(8);
    if (ui.button(r.cut_left(Ui::button_width("Cancel") + 4), "Cancel")) confirm_ = false;
    if (!yes) return;
    confirm_ = pushed_ = false;
    report(meetings_.remove(shown_->id));
    if (hits_) start(search(query_));
}

// The title, the problem, the summary, and the turns. Returns the height.
float MeetingsPane::document(Ui & ui, Rect area, Rect view) {
    if (!shown_) return 0;  // The last meeting went to the Trash in this pass.
    const Theme &   t = ui.theme();
    Canvas &        c = ui.canvas();
    const Meeting & m = *shown_;
    float           y = area.y;
    const auto      text = [&](std::string_view s, const Font & f, Color color, float line, float gap) {
        const TextBlock block(s, f, color, area.w * kTextPart, line);
        c.text(Point{ area.x, y }, block);
        ui.touch({ area.x, y, area.w, block.size().h }, { .label = s, .role = "text", .enabled = false });  // Only for VoiceOver.
        y += block.size().h + gap;
    };

    if (title_) rename(ui, { area.x, y, area.w, size::control_h }), y += 44;
    else text(m.shown_title(), { .size = 22, .weight = Weight::semibold }, t.text, 28, 18);
    if (const auto problem = trim(m.error.empty() ? m.warning : m.error); !problem.empty() && !m.in_progress) text(problem, { .size = size::control }, t.danger, 18, 16);
    // The microphone can be quiet for some seconds in each call. Only a call without the words of the user needs an answer.
    if (!m.in_progress && loaded_ && m.microphone.warning == "digital_silence" && !transcript_.has(MeetingTrack::microphone))
        text("Your microphone was silent for part of this call. Another app may have been using it with voice processing, so your side may be missing.", { .size = size::control }, t.warning, 18, 16);
    if (const auto summary = m.notes ? trim(m.notes->summary) : std::string_view(); !summary.empty()) {
        text("Summary", kHeading, t.text2, 16, 6);
        text(summary, { .size = 14 }, t.text, 20.5f, 20);
    }
    text(heading_of(m.status), kHeading, t.text2, 16, 8);
    if (!transcript_.empty()) {
        y += transcript_.draw(ui, { area.x, y, area.w, 0 }, view, loaded_ && !m.in_progress && !confirm_ && m.transcript == TranscriptKind::finished);
        if (m.in_progress && m.status != MeetingStatus::transcribing) c.text({ area.x, y, area.w, 16 }, "Listening…", kSub, t.text3), y += 24;
        return y - area.y;
    }
    // Most transcripts load before the next frame, so the message waits for a moment.
    double & since = ui.state<double>();
    if (!since) since = ui.time();
    if (loaded_ || ui.time() - since > 0.15) text(loaded_ ? no_turns(m) : "Loading transcript…", {}, t.text2, 20, 8);
    else ui.frame_after(151ms);
    return y - area.y;
}
void MeetingsPane::rename(Ui & ui, Rect r) {
    const float       save = Ui::button_width("Save"), cancel = Ui::button_width("Cancel");
    const FieldResult field = ui.text_field(r.cut_left(std::clamp(r.w - save - cancel - 12, 48.f, 320.f)), *title_, { .placeholder = "Meeting title", .focus = take_keys_, .max_bytes = 500 });
    if (field.focused) take_keys_ = false;
    r.cut_left(6);
    if (ui.button(r.cut_left(save), "Save", { .tone = Tone::on_card }) || field.submitted) save_title();
    r.cut_left(6);
    if (ui.button(r.cut_left(cancel), "Cancel") || field.cancelled) title_.reset();
}

}  // namespace cex
