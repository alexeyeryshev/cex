// The start of the feature, its settings, and the page without a recording.
#include "meetings_pane.hpp"
#include "parts.hpp"

namespace cex {
using namespace ui;

namespace {

constexpr Font                                    kSmall{ .size = size::sub, .weight = Weight::medium };
constexpr std::initializer_list<std::string_view> kPolicies = { "Ask", "Record", "Off" };
constexpr std::string_view                        kRules[]  = { "Ask each time", "Always record", "Don't offer" };

}  // namespace

// "Allowed", or a button. A click on another place of the row is a click on the button. The result comes later, from the system.
void MeetingsPane::permission(Ui & ui, Rect row, Permission p) {
    const Rect r = row.inset(size::row_pad, 0);
    if (actions_.granted(p)) return ui.canvas().text(r.moved(0, 0.5f), "Allowed", kSmall, ui.theme().text2, Align::right);
    const bool button = ui.button(r.at_right({ Ui::button_width("Allow"), 22 }), "Allow", { .tone = Tone::on_card });
    if (button || ui.touch(row).clicked) actions_.allow(p);
}

void MeetingsPane::setup(Ui & ui, Rect page) {
    page_header(ui, page, "Meetings");
    page_body(ui, page, [&](Column & column) {
        column.card([&](Card & card) {
            const Theme & t = ui.theme();
            card.custom(76, [&](Rect r) {
                r = r.inset(size::row_pad, 0);
                ui.title({ r.x, r.y + 16, r.w, 20 }, "Record calls on this Mac", { .size = size::headline });
                ui.canvas().text({ r.x, r.y + 39, r.w, 16 }, "Capture your mic and call audio on separate tracks. Everything stays local.", { .size = size::sub }, t.text2);
            });
            constexpr std::pair<Permission, std::string_view> rows[] = {
                { Permission::microphone, "Microphone" }, { Permission::system_audio, "System audio" }, { Permission::calendar, "Calendar (optional)" }
            };
            for (const auto & [p, label] : rows) {
                const Rect r = card.next();
                ui.dot({ r.x + size::row_pad + 4, r.center().y }, actions_.granted(p) ? t.ok : p == Permission::calendar ? t.text3 : t.warning);
                ui.canvas().text({ r.x + size::row_pad + 16, r.y + 0.5f, 220, r.h }, label, {}, t.text);
                permission(ui, r, p);
            }
            policy(card);
            card.custom(64, [&](Rect r) {
                Rect in = r.inset(size::row_pad, 18);
                if (ui.button(in.cut_right(Ui::button_width("Enable Meetings")), "Enable Meetings", { .tone = Tone::accent }))
                    report(settings_.update([](Settings & s) { s.meetings_enabled = true; }));
                in.cut_right(8);
                if (ui.button(in.cut_right(Ui::button_width("Record Now", "record.circle")), "Record Now", { .symbol = "record.circle" })) report(calls_.record());
                in.cut_right(12);
                note(ui, in, error_, t.danger);
            });
        });
    });
}
void MeetingsPane::policy(Card & card) {
    if (const auto to = card.choice({ .title = "When a call starts" }, kPolicies, static_cast<int>(settings_->meetings_policy)))
        report(settings_.update([&](Settings & s) { set_default_policy(s, static_cast<MeetingPolicy>(*to)); }));
}

void MeetingsPane::settings(Ui & ui, Rect page) {
    const Settings & s      = *settings_;
    const auto       toggle = [&](Card & card, const RowText & text, bool Settings::* value, bool enabled = true, Here here = {}) {
        if (card.toggle(text, s.*value, enabled, here)) report(settings_.update([&](Settings & now) { now.*value = !(now.*value); }));
    };
    page_body(ui, page, [&](Column & column) {
        column.card([&](Card & card) {
            toggle(card, { .title = "Automatic call detection" }, &Settings::meetings_enabled);
            policy(card);
            toggle(card, { .title = "Stop when call ends" }, &Settings::meetings_stop_on_end);
            const Retention        keep = s.meetings_retention == Retention::off ? Retention::week : s.meetings_retention;
            const std::string_view end  = trim(s.meetings_output_folder).empty() ? "Then to Trash, Markdown too" : "Then to Trash, Markdown stays";  // Short, for the smallest window.
            if (const auto to = card.choice({ .title = "Keep meetings", .detail = end }, { "24h", "7d", "30d", "Forever" }, static_cast<int>(keep) - 1)) {
                report(settings_.update([&](Settings & now) { now.meetings_retention = static_cast<Retention>(*to + 1); }));
                meetings_.refresh();
            }
            const Rect calendar = card.plain({ .title = "Calendar access" }, 80);
            permission(ui, { card.area().x, calendar.y, card.area().w, calendar.h }, Permission::calendar);
            toggle(card, { .title = "Remind me before meetings", .detail = "Five minutes before an event of the calendar" }, &Settings::meetings_reminder, actions_.granted(Permission::calendar));
        });
        column.section("Transcripts & Apps");
        column.card([&](Card & card) {
            toggle(card, { .title = "Show recording indicator", .detail = "Floating pill while a meeting records" }, &Settings::meetings_indicator);
            toggle(card, { .title = "Descriptive Markdown filenames" }, &Settings::meetings_descriptive_filenames);
            toggle(card, { .title = "Use speaker names in turns" }, &Settings::meetings_speaker_names);
            for (const CallRule & rule : calls_.rules()) call_rule(card, rule);
        });
    });
}
// An app or a website, the day of its last call, and what Cex does in the next one. Each click selects the next answer.
void MeetingsPane::call_rule(Card & card, const CallRule & rule) {
    Ui &                   ui    = card.ui;
    const auto             id    = ui.scope(rule.key);
    const std::string_view label = kRules[std::to_underlying(rule.policy)];
    const float            day   = rule.seen_ms ? 78 : 0, widest = std::ranges::max(kRules | std::views::transform([](std::string_view s) { return Ui::button_width(s); }));
    Rect                   right = card.plain({ .title = rule.label }, widest + day);
    const Rect             button = right.cut_right(widest).at_right({ Ui::button_width(label), 22 });
    if (day) ui.canvas().text(right.inset(0, 0.5f), day_label(rule.seen_ms, local_utc_offset(rule.seen_ms), actions_.now_ms()), { .size = size::caption }, ui.theme().text3);
    if (!ui.button(button, label, { .tone = Tone::on_card })) return;
    auto next = static_cast<MeetingPolicy>((std::to_underlying(rule.policy) + 1) % 3);
    if (next == MeetingPolicy::always_record && !rule.always) next = MeetingPolicy::never_offer;
    report(settings_.update([&](Settings & s) { set_policy(s, rule.key, rule.label, next); }));
}

void MeetingsPane::empty(Ui & ui, Rect r) {
    const Theme & t = ui.theme();
    const float   y = r.y + r.h * 0.44f, x = r.center().x;

    constexpr std::string_view hints[] = { "You’ll get an offer to record when a call starts.", "Recording begins as soon as a call starts.",
                                           "Record a call to get its transcript and notes here." };
    ui.empty_state({ r.x, y - 2, r.w, 0 }, "person.2.wave.2", "No meetings yet", hints[std::to_underlying(settings_->meetings_policy)]);
    const float w = Ui::button_width("Start recording") + 10;
    if (!meetings_.current() && ui.button({ x - w / 2, y + 54, w, 30 }, "Start recording", { .tone = Tone::on_card })) report(calls_.record());

    constexpr std::string_view times[] = { "7 days", "24 hours", "7 days", "30 days" };
    const auto                 keep    = std::to_underlying(settings_->meetings_retention);
    const std::string          note    = keep < std::size(times) ? std::format("Transcripts stay on this Mac for {}, then move to the Trash.", times[keep])
                                                                 : "Transcripts stay on this Mac until you move them to the Trash.";
    const Font                 font{ .size = size::caption };
    const float                left = x - (16 + text_width(note, font)) / 2;
    ui.canvas().symbol({ left, y + 102.5f, 12, 12 }, "lock", 10.5f, t.text3);
    ui.canvas().text({ left + 16, y + 101, r.w, 16 }, note, font, t.text3);
}

}  // namespace cex
