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

// "Allowed", or a button. The result of a click on it comes later, from the system.
void MeetingsPane::permission(Ui & ui, Rect r, Permission p) {
    if (actions_.granted(p)) return ui.canvas().text(r.moved(0, 0.5f), "Allowed", kSmall, ui.theme().text2, Align::right);
    if (ui.button(r.at_right({ Ui::button_width("Allow"), 22 }), "Allow", { .tone = Tone::on_card })) actions_.allow(p);
}

void MeetingsPane::setup(Ui & ui, Rect page) {
    page_header(ui, page, "Meetings");
    page_body(ui, page, [&](Column & column) {
        column.card([&](Card & card) {
            const Theme & t = ui.theme();
            card.custom(76, [&](Rect r) {
                r = r.inset(size::row_pad, 0);
                ui.canvas().text({ r.x, r.y + 16, r.w, 20 }, "Record calls on this Mac", { .size = size::headline, .weight = Weight::semibold }, t.text);
                ui.canvas().text({ r.x, r.y + 39, r.w, 16 }, "Capture your mic and call audio on separate tracks. Everything stays local.", { .size = size::sub }, t.text2);
            });
            constexpr std::pair<Permission, std::string_view> rows[] = {
                { Permission::microphone, "Microphone" }, { Permission::system_audio, "System audio" }, { Permission::calendar, "Calendar (optional)" }
            };
            for (const auto & [p, label] : rows) {
                const Rect r = card.next();
                ui.dot({ r.x + size::row_pad + 4, r.center().y }, actions_.granted(p) ? t.ok : p == Permission::calendar ? t.text3 : t.warning);
                ui.canvas().text({ r.x + size::row_pad + 16, r.y + 0.5f, 220, r.h }, label, {}, t.text);
                permission(ui, r.inset(size::row_pad, 0), p);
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
    const auto       toggle = [&](Card & card, std::string_view title, bool Settings::* value, Here here = {}) {
        if (card.toggle({ .title = title }, s.*value, true, here)) report(settings_.update([&](Settings & now) { now.*value = !(now.*value); }));
    };
    page_body(ui, page, [&](Column & column) {
        column.card([&](Card & card) {
            toggle(card, "Automatic call detection", &Settings::meetings_enabled);
            policy(card);
            toggle(card, "Stop when call ends", &Settings::meetings_stop_on_end);
            const Retention keep = s.meetings_retention == Retention::off ? Retention::week : s.meetings_retention;
            if (const auto to = card.choice({ .title = "Keep meetings", .detail = "Then they and their Markdown files go to the Trash" }, { "24h", "7d", "30d", "Forever" }, static_cast<int>(keep) - 1)) {
                report(settings_.update([&](Settings & now) { now.meetings_retention = static_cast<Retention>(*to + 1); }));
                meetings_.refresh();
            }
            permission(ui, card.plain({ .title = "Calendar access" }, 80), Permission::calendar);
        });
        column.section("Transcripts & Apps");
        column.card([&](Card & card) {
            toggle(card, "Descriptive Markdown filenames", &Settings::meetings_descriptive_filenames);
            toggle(card, "Use speaker names in turns", &Settings::meetings_speaker_names);
            constexpr std::pair<std::string_view, std::string_view> apps[] = { { kSlackKey, "Slack huddles" }, { "us.zoom.xos", "Zoom" }, { "com.brave.Browser", "Browser calls" } };
            for (const auto & [key, label] : apps) {
                const auto   id   = ui.scope(key);
                const auto   rule = std::to_underlying(policy_of(s, key));
                const float  w    = Ui::button_width(kRules[rule]);
                const auto   next = static_cast<MeetingPolicy>((rule + 1) % 3);
                if (ui.button(card.plain({ .title = label }, w).at_right({ w, 22 }), kRules[rule], { .tone = Tone::on_card }))
                    report(settings_.update([&](Settings & now) { set_policy(now, std::string(key), std::string(label), next); }));
            }
        });
    });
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
