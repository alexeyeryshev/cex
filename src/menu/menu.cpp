#include "menu.hpp"

#include "../base/files.hpp"
#include "../base/text.hpp"
#include "../ui/ui.hpp"

#include <ranges>

namespace cex {
using namespace ui;
using std::views::take;

namespace {

constexpr size_t kTranscripts = 5, kEvents = 3, kCaptures = 3, kLongest = 52;  // Characters of a line.
constexpr Size   kRow{ 272, 40 };

// "01:23", "1:02:03"
std::string clock(std::chrono::milliseconds t) {
    const auto label = duration_label(t.count());
    return label.size() < 5 ? "0" + label : label;
}

// "2026-12-21 at 10.00.00.png" for "Cex Screenshot 2026-12-21 at 10.00.00.png".
std::string capture_title(const std::string & path) {
    const std::string name = file_name(path);
    for (const std::string_view prefix : { "Cex Screenshot ", "Cex Recording ", "Hex Screenshot ", "Hex Recording ", "Cex " })
        if (name.starts_with(prefix)) return one_line(name.substr(prefix.size()), kLongest);
    return one_line(name, kLongest);
}
std::string capture_detail(const MenuState::Capture & c) {
    const auto type = upper(extension(c.path));
    return std::format("{} · {}", c.size, type == "JPEG" ? "JPG" : type);
}

// A capture with its picture. The user opens it with a click on the row, and copies or pins it with the buttons.
std::function<void()> capture_row(Ui & ui, const MenuState::Capture & c, const MenuActions & a) {
    const std::string title = capture_title(c.path), detail = capture_detail(c);
    const Rect        row = ui.bounds(), copy_box = row.at_right({ 22, 22 }, 12), pin_box = copy_box.moved(-26, 0);
    const Touch       copy  = ui.touch(copy_box, { .label = "Copy", .tooltip = "Copy" });
    const Touch       pin   = c.movie ? Touch{} : ui.touch(pin_box, { .label = "Pin to screen", .tooltip = "Pin to screen" });
    const Touch       open  = ui.touch(row, { .label = title + ", " + detail, .role = "row" });
    const bool        hover = ui.hovers(row);

    Canvas &      canvas = ui.canvas();
    const Theme & t      = ui.theme();
    if (hover) canvas.fill(row.inset(6, 1), t.accent, 6);
    const auto button = [&](Rect box, const Touch & touch, std::string_view symbol) {
        if (touch.hover) canvas.fill(box, fade(kWhite, 0.22f), box.w / 2);
        canvas.symbol(box, symbol, 12, touch.hover ? kWhite : hover ? fade(kWhite, 0.82f) : t.text2, Weight::medium, true);
    };
    button(copy_box, copy, "doc.on.doc");
    if (!c.movie) button(pin_box, pin, "pin");

    const Rect picture = row.at_left({ 36, 24 }, 14);
    if (c.picture && *c.picture) canvas.image(picture, *c.picture, 4, Fit::fill);
    else canvas.fill(picture, hover ? fade(kWhite, 0.18f) : t.text3, 4);
    if (c.movie) {
        const Point m = picture.center();
        canvas.fill(picture.centered({ 14, 14 }), gray(0, 0.55f), 7);
        canvas.fill(Path().move({ m.x - 2, m.y - 3.5f }).line({ m.x + 3.6f, m.y }).line({ m.x - 2, m.y + 3.5f }).close(), gray(255, 0.95f));
    }
    canvas.border(picture, { hover ? fade(kWhite, 0.25f) : fade(t.text, 0.16f), 0.5f }, 4);

    const float x = picture.right() + 8, width = (c.movie ? copy_box : pin_box).x - 8 - x;
    canvas.text({ x, 5, width, 15 }, title, { .size = 12.5f, .weight = Weight::medium }, hover ? kWhite : t.text);
    canvas.text({ x, 21, width, 12.5f }, detail, { .size = 10.5f }, hover ? fade(kWhite, 0.8f) : t.text2);

    const auto & action = copy.clicked ? a.copy_capture : pin.clicked ? a.pin_capture : a.open_capture;
    if (!action || !(copy.clicked || pin.clicked || open.clicked)) return {};
    return [action, path = c.path] { action(path); };
}

// A list with one selection.
std::vector<MenuItem> choices(const std::vector<MenuState::Choice> & list, const std::function<void(const std::string &)> & select) {
    std::vector<MenuItem> out;
    for (const auto & c : list) out.push_back({ .title = one_line(c.name, kLongest), .checked = c.selected, .action = [select, id = c.id] { select(id); } });
    return out;
}

}  // namespace

std::string status_line(const MenuState & s) {
    const auto        selected = std::ranges::find(s.models, true, &MenuState::Choice::selected);
    const std::string model    = selected == s.models.end() ? "" : selected->name;
    const bool        failed   = s.model == MenuState::Model::failed;
    if (s.activity.meeting) return std::format("Recording meeting · {}{}{}", clock(*s.activity.meeting), s.activity.warning.empty() ? "" : " · ", s.activity.warning);
    if (s.paused) return "Shortcuts paused · " + (failed || model.empty() ? "No speech model" : model);
    if (s.secure_input) return "Secure Input active · Escape and F keys paused";
    if (model.empty()) return s.models.empty() ? "No speech model installed" : "No speech model selected";
    if (failed) return "Model unavailable";
    if (s.model == MenuState::Model::loading) return std::format("Warming {}…", model);
    constexpr std::string_view kNow[] = { "Ready", "Listening…", "Transcribing…", "Error" };
    return std::format("{} · {}", kNow[std::to_underlying(s.activity.dictation)], model);
}

std::vector<MenuItem> menu_items(SettingsStore & settings, const MenuState & s, const MenuActions & a) {
    std::vector<MenuItem> out;
    const auto add    = [&](MenuItem item) { out.push_back(std::move(item)); };
    const auto line   = [&] { add(MenuItem::line()); };
    const auto text   = [&](std::string title) { add({ .title = std::move(title) }); };  // Without an action, an item is gray.
    const auto open   = [&](Tab tab) { return [open = a.open, tab] { open(tab); }; };
    const auto change = [&](auto f) { return [&settings, f] { (void)settings.update(f); }; };
    const bool screen = settings->capture_enabled, movie = s.activity.movie.has_value(), has_text = !s.last.empty();

    if (movie) {
        text("Recording screen · " + clock(*s.activity.movie));
        add({ .title = "Stop Screen Recording", .symbol = "stop.circle.fill", .red = true, .action = a.stop_movie });
        line();
    }
    text(status_line(s));
    if (s.activity.meeting) add({ .title = "Stop Meeting Recording", .symbol = "stop.circle", .action = a.stop_meeting });
    else if (settings->meetings_enabled && !s.activity.busy_meeting) add({ .title = "Record Meeting", .symbol = "record.circle", .action = a.record_meeting });
    if (settings->meetings_enabled || s.activity.busy_meeting) add({ .title = "Copy Last Meeting Transcript", .symbol = "text.bubble", .action = a.copy_meeting });
    const bool listens = s.activity.dictation == Activity::Dictation::listening;
    add({ .title = listens ? "Stop Dictation" : std::format("Start Dictation ({})", settings->hotkey.label()), .symbol = "waveform", .action = a.toggle_dictation });
    add({ .title = "Transcribe Audio File…", .symbol = "waveform.circle", .action = a.transcribe_file });
    if (screen) add({ .title = "Annotate Screen…", .symbol = "pencil.tip.crop.circle", .action = a.annotate });
    line();

    const bool standard = settings->paste_last_hotkey == Binding::paste_last();  // Another shortcut can be more than one key.
    add({ .title = "Paste Last Transcript", .symbol = "doc.on.clipboard", .key = standard ? "v" : "", .mods = mod::left_opt | mod::left_shift, .enabled = has_text, .action = a.paste_last });
    add({ .title = "Paste Last Picker…", .symbol = "list.bullet", .action = a.open_picker });
    add({ .title = "Copy Last Transcript", .symbol = "text.alignleft", .enabled = has_text, .action = [copy = a.copy, last = s.last] { copy(last); } });
    if (!s.transcripts.empty()) {
        std::vector<MenuItem> recent;
        for (const auto & t : s.transcripts | take(kTranscripts)) recent.push_back({ .title = one_line(t, kLongest), .action = [copy = a.copy, t] { copy(t); } });
        add({ .title = "Recent Transcripts", .symbol = "clock.arrow.circlepath", .children = std::move(recent) });
    }
    line();

    if (!s.models.empty()) add({ .title = "Speech Model", .symbol = "waveform.badge.mic", .children = choices(s.models, a.select_model) });
    auto microphones = s.microphones;
    microphones.insert(microphones.begin(), { .id = "", .name = "System Default", .selected = std::ranges::none_of(s.microphones, &MenuState::Choice::selected) });
    const auto use = [&settings](const std::string & uid) { (void)settings.update([&](Settings & to) { to.mic_uid = uid; }); };
    add({ .title = "Microphone", .symbol = "mic", .children = choices(microphones, use) });
    add({ .title = "Smart Cleanup", .checked = settings->cleanup_enabled, .action = change([](Settings & to) { to.cleanup_enabled = !to.cleanup_enabled; }) });
    const bool sounds = settings->sfx_preset != Sound::off;
    add({ .title = "Sound Effects", .checked = sounds, .action = change([sounds](Settings & to) { to.sfx_preset = sounds ? Sound::off : Sound::thock; }) });
    add({ .title = s.paused ? "Resume Shortcuts" : "Pause Shortcuts", .symbol = s.paused ? "play.circle" : "pause.circle", .checked = s.paused, .action = a.toggle_pause });
    line();

    if (!s.events.empty()) {
        text("Upcoming");
        for (const auto & e : s.events | take(kEvents)) {
            const std::string     start = " · " + e.start;
            std::function<void()> show  = open(Tab::meetings);
            if (!e.link.empty()) show = [open_url = a.open_url, link = e.link] { open_url(link); };
            add({ .title = one_line(e.title, kLongest - start.size()) + start, .action = std::move(show) });
        }
        line();
    }
    add({ .title = s.activity.call && !s.activity.busy_meeting ? "Call Detected · Meetings…" : "Meetings…", .symbol = "mic", .action = open(Tab::meetings) });
    add({ .title = "History", .symbol = "clock.arrow.circlepath", .action = open(Tab::history) });
    add({ .title = "Vocabulary", .symbol = "text.book.closed", .action = open(Tab::vocabulary) });

    if (screen) {
        const auto folder = [&](bool movies) { return [open_folder = a.open_folder, movies] { open_folder(movies); }; };
        const bool any    = !s.captures.empty();
        const auto again  = [restore = a.restore_capture, path = any ? s.captures[0].path : ""] { restore(path); };
        line();
        add({ .title = "Take Screenshot", .symbol = "viewfinder", .action = a.capture_area });
        add({ .title = "Copy Text (OCR)", .symbol = "text.viewfinder", .action = a.copy_text });
        if (!movie) add({ .title = "Record Screen", .symbol = "video", .action = a.record_screen });
        add({ .title    = "More Capture",
              .children = { { .title = "Capture Area", .symbol = "rectangle.dashed", .action = a.capture_area },
                            { .title = "Capture Window", .symbol = "macwindow", .action = a.capture_window },
                            { .title = "Capture Full Screen", .symbol = "display", .action = a.capture_screen },
                            MenuItem::line(),
                            { .title = "Restore Last Capture", .symbol = "arrow.uturn.backward.square", .enabled = any, .action = again },
                            { .title = "Screenshot History…", .symbol = "clock.arrow.circlepath", .action = open(Tab::captures) },
                            { .title = "Open Screenshots Folder", .symbol = "folder", .action = folder(false) },
                            { .title = "Open Recordings Folder", .symbol = "folder", .action = folder(true) } } });
        if (any) {
            line();
            for (const auto & c : s.captures | take(kCaptures)) add({ .title = capture_title(c.path), .view = [c, a](Ui & ui) { return capture_row(ui, c, a); }, .size = kRow });
            add({ .title = "View History", .action = open(Tab::captures) });
        }
    }
    line();

    add({ .title = "Appearance", .action = open(Tab::appearance) });
    add({ .title = "Settings…", .key = ",", .mods = mod::left_cmd, .action = open(Tab::general) });
    add({ .title = "Launch at Login", .checked = s.starts_at_login, .action = [set = a.set_starts_at_login, on = !s.starts_at_login] { set(on); } });
    if (!s.update.empty()) add({ .title = s.update, .enabled = s.can_update, .action = a.press_update });
    line();
    add({ .title = "Quit Cex", .key = "q", .mods = mod::left_cmd, .action = a.quit });
    return out;
}

StatusLook status_look(const Settings & s, const Activity & a) {
    using enum StatusLook::Icon;
    const bool meeting = a.meeting && s.meetings_indicator && !s.hide_meeting_menu_bar_timer;
    const auto time    = a.movie ? a.movie : meeting ? a.meeting : std::nullopt;
    const auto icon    = [&] {
        switch (a.dictation) {  // The dictation goes first, because the user looks for its answer.
            case Activity::Dictation::listening: return recording;
            case Activity::Dictation::transcribing: return idle;
            case Activity::Dictation::error: return error;
            case Activity::Dictation::idle: break;
        }
        return a.movie ? movie : meeting ? recording : a.call && !a.busy_meeting ? call : idle;
    };
    return { .icon = icon(), .title = time ? " " + clock(*time) : "", .visible = !s.hide_menu_bar_icon || a.busy_meeting || a.movie, .grail = s.app_icon == AppIcon::grail };
}

}  // namespace cex
