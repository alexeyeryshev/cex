#include "modes.hpp"

#include "../base/clock.hpp"
#include "../base/text.hpp"
#include "../text/pipeline.hpp"

namespace cex {
using namespace ui;

namespace {

constexpr size_t           kMaxModes = 64, kMaxCommands = 256;
constexpr std::string_view kTabNames[] = { "Modes", "Commands" };
constexpr std::string_view kStyles[]   = { "Verbatim", "Polished", "Casual", "Notes" };

// "com.apple.Notes" is an app, and "app.slack.com" is a website.
bool is_host(std::string_view name) {
    constexpr std::string_view kCompanies[] = { "com.", "org.", "io.", "net.", "us.", "co." };
    constexpr std::string_view kDomains[]   = { ".com", ".org", ".io", ".net", ".dev", ".ai", ".app", ".co", ".edu", ".gov", ".uk", ".de", ".jp", ".xyz", ".gg" };
    if (!name.contains('.') || std::ranges::any_of(name, is_space)) return false;
    return std::ranges::any_of(kDomains, [&](auto end) { return ends_ascii(name, end); }) || std::ranges::none_of(kCompanies, [&](auto start) { return starts_ascii(name, start); });
}

struct Chip {
    std::string_view name;
    bool Mode::* on;
};
constexpr Chip kChips[] = { { "CJK", &Mode::cjk_spacing }, { "Send", &Mode::send }, { "Clean", &Mode::clean } };
// A switch that looks like a small button. A `useless` one has no effect now.
bool chip(Ui & ui, Rect r, std::string_view text, const std::string & label, bool on, bool useless, Here here = {}) {
    const Theme & t     = ui.theme();
    const Touch   touch = ui.touch(r.inset(-2), { .label = label, .value = on ? "1" : "0", .role = "switch" }, here);
    const bool    lit   = touch.hover || touch.press;
    const Color   fill  = useless ? t.well : on ? tint(t.card, t.accent, lit ? 0.24f : 0.16f) : lit ? t.row_hover : t.well;
    ui.canvas().box(r, fill, useless ? Border{ t.separator, 0.5f } : Border{ on ? tint(fill, t.accent, 0.58f) : t.card_rim }, size::control_radius);
    ui.canvas().text(r.moved(0, 0.5f), text, { .size = size::control, .weight = Weight::medium }, useless ? t.text3 : on ? t.accent_ink : t.text2, Align::center);
    return touch.clicked;
}

}  // namespace

Places parse_places(std::string_view text) {
    Places     out;
    const auto add = [](std::vector<std::string> & to, std::string_view name) {
        if (!name.empty() && std::ranges::none_of(to, [&](const auto & s) { return equal_ascii(s, name); })) to.emplace_back(name);
    };
    for (std::string_view name : split(text, ',')) {
        name            = trim(name);
        const bool host = starts_ascii(name, "host:"), app = starts_ascii(name, "app:");
        if (host || app) name = trim(name.substr(name.find(':') + 1));
        if (host || (!app && is_host(name))) add(out.hosts, host_of(name));
        else add(out.apps, name);
    }
    return out;
}
std::string summary_of(const Mode & mode) {
    if (mode.global) return "Default for all apps";
    std::vector<std::string_view> places(mode.apps.begin(), mode.apps.end());
    places.append_range(mode.hosts);
    std::string out = places.empty() ? "Unscoped" : join(places, ", ");
    if (!mode.language.empty()) out += " · " + mode.language;
    if (!mode.replacements.empty()) out += std::format(" · {} rules", mode.replacements.size());
    return out;
}

void ModesPane::draw(Ui & ui, Rect page) {
    const Rect header = page_header(ui, page, "Modes");
    if (const auto tab = ui.segments(header.at_right({ Ui::segments_width(kTabNames), size::control_h }), kTabNames, commands_)) {
        commands_ = *tab;
        ++visit_;  // The list starts at its top.
        clear(ui);
        if (settings_->haptics) ui.haptic();
    }
    const AddBar      bar(page_column(page), false);
    const FieldResult f = commands_ ? bar.draw(ui, fields_, "Say this", "Insert this") : bar.draw(ui, fields_, "Mode name", "Apps or sites, like Slack or github.com");
    if (f.changed) note_.clear();
    if (f.submitted) commands_ ? add_command(ui) : add_mode(ui);
    if (f.cancelled) clear(ui);
    bar.note(ui, !note_.empty() ? note_ : commands_ ? "Say a short phrase to insert text you use often." : "Give each app or site its own style and output rules.");

    const auto visit = ui.scope(visit_);
    bar.list(ui, page, size::section_gap, [&](Rect area) { return commands_ ? commands(ui, area) : modes(ui, area); });
    if (const auto change = std::exchange(change_, {})) save(ui, change);
}

float ModesPane::modes(Ui & ui, Rect area) {
    if (settings_->dictation_modes.empty()) return empty_list(ui, area, "No modes yet", "Add one to give an app or site its own style.");
    const Theme & t  = ui.theme();
    Canvas &      c  = ui.canvas();
    const float   styles = Ui::segments_width(kStyles);
    float         chips  = 4 * (std::size(kChips) - 1);
    for (const Chip & k : kChips) chips += Ui::button_width(k.name);
    const bool wraps = styles + chips + 2 * size::row_pad + 8 > area.w;

    float y = area.y;
    for (size_t i = 0; i < settings_->dictation_modes.size(); ++i) {
        const Mode & mode  = settings_->dictation_modes[i];
        const auto   s     = ui.scope(mode.id);
        const Rect   card{ area.x, y, area.w, size::row * (wraps ? 3 : 2) }, top{ card.x, card.y, card.w, size::row };
        const auto   name  = mode.name.empty() ? "Untitled" : mode.name;
        ui.card(card);

        const Font  bold{ .weight = Weight::semibold };
        Rect        text = top.inset(size::row_pad, 0).moved(0, 0.5f);
        if (!mode.global) {
            const Rect trash = top.at_right({ size::icon_hit, size::icon_hit }, 11);
            text.w           = trash.x - 8 - text.x;
            if (ui.icon_button(trash.inset(-4), "trash", { .tooltip = "Delete" })) change_ = [i](Settings & to) { to.dictation_modes.erase(to.dictation_modes.begin() + static_cast<ptrdiff_t>(i)); };
        }
        c.text(text.cut_left(std::min(text_width(name, bold) + 1, text.w * 0.45f)), name, bold, t.text);
        text.cut_left(7);
        c.text(text, summary_of(mode), { .size = size::sub }, t.text2);

        const float cy = top.bottom() + 9;
        if (const auto style = ui.segments({ card.x + size::row_pad, cy, styles, size::control_h }, kStyles, std::to_underlying(mode.style), name))
            change_ = [i, style](Settings & to) { to.dictation_modes[i].style = static_cast<Style>(*style); };
        Rect at{ wraps ? card.x + size::row_pad : card.right() - size::row_pad - chips, wraps ? cy + size::row : cy, 0, size::control_h };
        for (const Chip & k : kChips) {
            at.w = Ui::button_width(k.name);
            const auto key     = ui.scope(k.name);
            const bool useless = k.on == &Mode::clean && mode.style == Style::verbatim;
            if (chip(ui, at, k.name, std::format("{}: {}", name, k.name), mode.*k.on, useless)) {
                if (useless) note_ = "Verbatim skips cleanup. Pick Polished, Casual, or Notes to use it.";
                else change_ = [i, on = k.on](Settings & to) { to.dictation_modes[i].*on = !(to.dictation_modes[i].*on); };
            }
            at.x += at.w + 4;
        }
        y += card.h + 12;
    }
    return y - 12 - area.y;
}

float ModesPane::commands(Ui & ui, Rect area) {
    const auto & all = settings_->personal_commands;
    if (all.empty()) return empty_list(ui, area, "No commands yet", "Add a phrase to say and the text it inserts.");
    const Theme & t = ui.theme();
    Canvas &      c = ui.canvas();
    ui.card({ area.x, area.y, area.w, size::row * static_cast<float>(all.size()) });
    Card card(ui, area);
    for (size_t i = 0; i < all.size(); ++i) {
        const TextCommand & command = all[i];
        const auto          s       = ui.scope(command.id);
        const Rect          r       = card.next(), on = r.at_right({ size::switch_w, size::switch_h }, size::row_pad), trash{ on.x - 32, r.y + 9, size::icon_hit, size::icon_hit };
        const auto          trigger = command.trigger.empty() ? "Trigger" : command.trigger;
        const float         x = r.x + size::row_pad, w = trash.x - 8 - x, left = std::max((w - 22) * 0.4f, 0.f);
        c.text({ x, r.y + 0.5f, left, r.h }, trigger, {}, t.text2);
        c.symbol({ x + left + 8, r.center().y - 6, 12, 12 }, "arrow.right", size::micro, t.text3, Weight::medium);
        c.text({ x + left + 30, r.y + 0.5f, w - left - 30, r.h }, command.text.empty() ? "No replacement" : one_line(command.text, 300), { .weight = Weight::medium }, command.text.empty() ? t.text3 : t.text);
        if (ui.icon_button(trash.inset(-4), "trash", { .tooltip = "Delete" })) change_ = [i](Settings & to) { to.personal_commands.erase(to.personal_commands.begin() + static_cast<ptrdiff_t>(i)); };
        if (ui.toggle(on, command.enabled, trigger)) change_ = [i](Settings & to) { to.personal_commands[i].enabled = !to.personal_commands[i].enabled; };
    }
    return card.height();
}

// --- Changes ----------------------------------------------------------------------------------------------------

void ModesPane::clear(Ui & ui) {
    fields_ = {};
    fields_.focus(ui, 0);
    note_.clear();
}
bool ModesPane::save(Ui & ui, const std::function<void(Settings &)> & change) {
    const bool ok = settings_.update(change).has_value();
    note_         = ok ? "" : commands_ ? "Could not save personal commands." : "Could not save dictation modes.";
    if (ok && settings_->haptics) ui.haptic();
    return ok;
}

void ModesPane::add_mode(Ui & ui) {
    const std::string name   = one_line(fields_.left, 48);
    Places            places = parse_places(fields_.right);
    const size_t      n      = settings_->dictation_modes.size();
    if (name.empty()) return note_ = "Enter a mode name.", fields_.focus(ui, 0);
    if (n >= kMaxModes) return void(note_ = "Maximum number of modes reached.");
    if (places == Places{}) return note_ = "Enter at least one app name, bundle ID, or host.", fields_.focus(ui, 1);
    if (!save(ui, [&](Settings & s) { s.dictation_modes.push_back({ .id = std::format("mode-{}-{}", now_ms(), n), .name = name, .apps = std::move(places.apps), .hosts = std::move(places.hosts) }); })) return;
    clear(ui);
    note_ = "Added mode: " + name;
}
void ModesPane::add_command(Ui & ui) {
    const std::string trigger = one_line(fields_.left, 64), text(trim(fields_.right));
    const auto &      all     = settings_->personal_commands;
    if (trigger.empty()) return note_ = "Enter a trigger phrase.", fields_.focus(ui, 0);
    if (text.empty()) return note_ = "Enter text to insert.", fields_.focus(ui, 1);
    if (std::ranges::any_of(all, [&](const TextCommand & c) { return equal_ascii(trim(c.trigger), trigger); })) return void(note_ = "A command with that trigger already exists.");
    if (all.size() >= kMaxCommands) return void(note_ = "Maximum number of commands reached.");
    if (!save(ui, [&](Settings & s) { s.personal_commands.push_back({ .id = std::format("cmd-{}-{}", now_ms(), all.size()), .trigger = trigger, .text = text }); })) return;
    clear(ui);
    note_ = "Added command: " + trigger;
}

}  // namespace cex
