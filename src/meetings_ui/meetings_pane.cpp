#include "meetings_pane.hpp"

#include "../base/files.hpp"
#include "../system/clipboard.hpp"
#include "../window/find.hpp"
#include "parts.hpp"

namespace cex {
using namespace ui;

namespace {

constexpr float kSplit = 576, kWidest = 1120;  // From this width of the page, it shows both parts.
constexpr float kRow = 56, kRowGap = 2;
constexpr Font  kSub{ .size = size::sub };

// The turns with the names that the user wants to see.
std::vector<MeetingTurn> turns_of(Meeting m, std::span<const MeetingLine> lines, bool names) {
    if (!names) m.speakers.clear();
    return meeting_turns(m, lines);
}

// The first line of an error, without its period.
std::string_view reason(const Meeting & m) {
    std::string_view s = trim(m.error.empty() ? m.warning : m.error);
    s                  = trim(s.substr(0, s.find_first_of("\r\n")));
    return s.size() > 1 && s.ends_with('.') ? s.substr(0, s.size() - 1) : s;
}
// The second line of a row.
std::string state_line(const Meeting & m, int64_t now) {
    const std::string length = length_label(m.length_ms(now));
    switch (m.status) {
        case MeetingStatus::starting:
        case MeetingStatus::recording: return dotted({ "Recording", trim(m.app) });
        case MeetingStatus::transcribing: return dotted({ "Transcribing", trim(m.app) });
        case MeetingStatus::failed: return dotted({ "Failed", reason(m) });
        case MeetingStatus::interrupted: return dotted({ "Interrupted", trim(m.app), length });
        case MeetingStatus::complete: return dotted({ trim(m.app), length });
    }
    return {};
}

}  // namespace

// --- The state ---------------------------------------------------------------------------------------------------

MeetingsPane::MeetingsPane(SettingsStore & settings, Meetings & meetings, Calls & calls, MeetingsActions actions)
    : settings_(settings), meetings_(meetings), calls_(calls), actions_(std::move(actions)) {
    transcript_.remove = [this](const MeetingTurn & turn) {
        start(change([id = shown_->id, turn](const MeetingLibrary & files) { return files.delete_turn(id, turn); }));
    };
    transcript_.name = [this](const MeetingTurn & turn, const std::string & name) {
        start(change([id = shown_->id, who = turn.speaker, name](const MeetingLibrary & files) { return files.name_speaker(id, who, name); }));
    };
}

void MeetingsPane::shown() {
    connections_ = {
        meetings_.changed.connect([this] { listed_ = true, update(); }),
        calls_.changed.connect([this] { redraw(); }),
        settings_.changed.connect([this](const Settings & old) {
            if (old.meetings_speaker_names != settings_->meetings_speaker_names) loaded_ = false;
            update();
        }),
    };
    listed_ = !meetings_.list().empty();
    meetings_.refresh();
    update();
}
void MeetingsPane::hidden() {
    connections_ = {};
    meetings_.end_search();
    query_.clear();
    hits_.reset();
    searched_.clear();
    shown_.reset();
    transcript_.set({});
    watch_.reset();
    ++reads_;
}

bool MeetingsPane::needs_setup() const { return view_ == View::recordings && !settings_->meetings_enabled && meetings_.list().empty() && !meetings_.current(); }

// Without this permission, a recording has only the voice of the user.
bool MeetingsPane::needs_sound() const { return (settings_->meetings_enabled || meetings_.current()) && !actions_.granted(Permission::system_audio); }

// The running meeting is newer than its file.
const Meeting & MeetingsPane::newest(const Meeting & m) const {
    const Meeting * now = meetings_.current();
    return now && now->id == m.id ? *now : m;
}
size_t MeetingsPane::row() const {
    if (hits_) return hit_;
    const auto list = meetings_.list();
    const auto at   = std::ranges::find(list, selected_, &Meeting::id);
    return at == list.end() ? 0 : static_cast<size_t>(at - list.begin());
}
const Meeting * MeetingsPane::selected() const {
    const auto list = meetings_.list();
    if (list.empty()) return nullptr;
    if (!hits_) return &newest(list[row()]);
    const auto at = hits_->empty() ? list.end() : std::ranges::find(list, (*hits_)[hit_].meeting_id, &Meeting::id);
    return at == list.end() ? nullptr : &newest(*at);
}

// Runs after a change of the meetings, of the selection, or of the search. The reader loads the selected meeting.
void MeetingsPane::update() {
    const Meeting * m = selected();
    if (!m || !shown_ || shown_->id != m->id) {
        ++visit_, ++reads_;
        loaded_ = confirm_ = false;
        title_.reset();
        transcript_.set({});
        shown_ = m ? std::optional(*m) : std::nullopt;
    }
    if (m) selected_ = m->id;
    if (m && m == meetings_.current()) {
        shown_  = *m;
        loaded_ = true;
        transcript_.set(turns_of(*m, meetings_.current_lines(), settings_->meetings_speaker_names));
    } else if (m && (!loaded_ || *shown_ != *m)) {
        start(read(m->folder));
    }
    redraw();
}
Task<> MeetingsPane::read(std::string folder) {
    const auto alive = alive_.weak();
    const auto files = meetings_.library();
    const bool names = settings_->meetings_speaker_names;
    const auto id    = ++reads_;
    co_await background();
    auto m     = files.load(folder);
    auto turns = m ? turns_of(*m, files.lines(*m), names) : std::vector<MeetingTurn>();
    co_await main_thread();
    if (alive.expired() || id != reads_) co_return;
    if (m) shown_ = std::move(*m);
    loaded_ = true;
    transcript_.set(std::move(turns));
    redraw();
}
// Changes the meeting on another thread. Then the reader shows the new one.
template <class F> Task<> MeetingsPane::change(F edit) {
    const auto alive  = alive_.weak();
    const auto folder = shown_->folder;
    const auto result = co_await meetings_.edit(std::move(edit));
    if (alive.expired()) co_return;
    report(result);
    if (result && shown_ && shown_->folder == folder) {
        title_.reset();
        start(read(folder));
    }
    if (hits_) meetings_.end_search(), start(search(query_));
    redraw();
}
void MeetingsPane::save_title() {
    start(change([id = shown_->id, title = *title_](const MeetingLibrary & files) { return files.rename(id, title); }));
}

void MeetingsPane::open(View view) {
    view_    = view;
    confirm_ = false;
    title_.reset();
    update();
}
void MeetingsPane::select(size_t row) {
    if (hits_) hit_ = row;
    else selected_ = meetings_.list()[row].id;
    confirm_ = false;
    title_.reset();
    error_.clear();
    update();
}
void MeetingsPane::look_for(std::string query) {
    query_ = std::move(query);
    if (!trim(query_).empty()) return start(search(query_));
    hits_.reset();
    to_row_ = true;
    update();
}
// The list shows all meetings until the first result arrives.
Task<> MeetingsPane::search(std::string query) {
    const auto alive = alive_.weak();
    auto       hits  = co_await meetings_.search(query);
    if (alive.expired()) co_return;
    if (query_.empty()) meetings_.end_search();
    if (query != query_) co_return;
    hits_   = std::move(hits);
    hit_    = 0;
    to_row_ = true;
    update();
}

std::vector<Findable> MeetingsPane::find(std::string_view query) const {
    const bool            none = trim(query).empty();  // The user opens the quick find, perhaps before this page.
    std::vector<Findable> out;
    if (none || searched_.empty()) searched_ = meetings_.library().list();
    for (const Meeting & m : searched_) {
        if (none && out.size() == 3) break;
        Findable f{ std::string(m.shown_title()), "Meeting", "person.2.wave.2", "", [this, id = m.id] { wanted_ = id; }, true };
        if (find_score(f, query)) out.push_back(std::move(f));
    }
    return out;
}

void MeetingsPane::copy(const Meeting & m, Copy what) {
    if (what == Copy::prompt) clipboard::copy(agent_prompt(m));
    else calls_.copy_text(m);
    copied_     = std::pair(m.id, what);
    copied_end_ = Timer::once(1500ms, [this] { copied_.reset(), redraw(); });
}
void MeetingsPane::show_file(const Meeting & m) const { actions_.reveal(file_exists(m.export_path) ? m.export_path : m.folder); }

// --- The page ----------------------------------------------------------------------------------------------------

void MeetingsPane::draw(Ui & ui, Rect page) {
    // The field for the title is gone, so the keyboard comes back to the page.
    if (bool & renames = ui.state<bool>(); std::exchange(renames, title_.has_value()) && !title_) ui.focus_none();
    if (!wanted_.empty() && std::ranges::contains(meetings_.list(), wanted_, &Meeting::id)) {
        selected_ = std::exchange(wanted_, {});
        pushed_   = true;
        look_for("");
        open(View::recordings);
    }
    if (!listed_) return void(page_header(ui, page, "Meetings"));
    // The page looks for new permissions while it shows them.
    if (view_ == View::recordings && !needs_setup() && !needs_sound()) watch_.reset();
    else if (!watch_) watch_ = actions_.watch();
    if (needs_setup()) return setup(ui, page);

    split_    = page.w >= kSplit;
    Rect body = page_column(page, split_ ? kWidest : size::max_column);
    header(ui, page, body);
    if (view_ == View::settings) return settings(ui, page), keys(ui);
    ScrollState * scroll = nullptr;
    body.cut_top(44);
    body.cut_bottom(1);
    silence(ui, body);
    const Rect side{ body.x, body.y, split_ ? std::clamp(body.w * 0.4f, 250.f, 316.f) : body.w, body.h };
    if (meetings_.list().empty()) {
        if (calls_.offer()) offer(ui, { side.x, side.y + size::control_h, side.w, 70 }), body.cut_top(70);
        empty(ui, body);
    } else if (!split_ && pushed_ && shown_) {
        scroll = narrow_reader(ui, page, body);
    } else {
        list(ui, side);
        if (split_) {
            body.cut_left(side.w + 16);
            ui.canvas().fill({ body.x, body.y - 2, 1, page.bottom() - body.y + 2 }, fade(ui.theme().divider, 0.85f));
            body.cut_left(16);
            scroll = reader(ui, body);
        }
    }
    keys(ui);
    if (scroll && !ui.editing()) ui.scroll_keys(*scroll);
}

// A side that Cex cannot hear, and the way to the settings of macOS.
void MeetingsPane::silence(Ui & ui, Rect & body) {
    std::vector<Banner>     rows;
    std::vector<Permission> pages;
    if (calls_.silence() == Silence::microphone) {
        rows.push_back({ "mic.slash.fill", text_of(Silence::microphone), "Another app may be using it, so your side may be missing.", "Open System Settings" });
        pages.push_back(Permission::microphone);
    }
    if (needs_sound()) {
        rows.push_back({ "speaker.slash.fill", "Cex can’t hear the other participants", "Only your microphone is recorded until you allow System Audio Recording.", "Open System Settings" });
        pages.push_back(Permission::system_audio);
    }
    if (!rows.empty()) body.cut_top(8);  // The buttons of the header are near.
    Column column(ui, body);
    if (const auto i = column.banners(rows)) actions_.allow(pages[static_cast<size_t>(*i)]);
    body.cut_top(column.height());
}

void MeetingsPane::header(Ui & ui, Rect page, Rect column) {
    constexpr std::string_view views[] = { "Recordings", "Settings" };
    const float                name = ui.title_width("Meetings");
    const Rect                 tabs{ column.x + name, page.y + 14, Ui::segments_width(views), size::control_h };
    ui.title({ column.x, page.y, name, size::header + 1 }, "Meetings");
    if (view_ == View::settings || meetings_.list().empty()) ui.canvas().hairline(page.x + 0.5f, page.y + size::header, page.w - 1, ui.theme().divider);
    record_button(ui, { tabs.right() + 12, tabs.y, column.right() - tabs.right() - 12, tabs.h });
    if (const auto to = ui.segments(tabs, views, static_cast<int>(view_))) open(static_cast<View>(*to));
}
void MeetingsPane::record_button(Ui & ui, Rect r) {
    const Theme &   t    = ui.theme();
    Canvas &        c    = ui.canvas();
    const Meeting * now  = meetings_.current();
    const bool      live = meetings_.recording();
    if (now && !live) return note(ui, r, now->status == MeetingStatus::starting ? "Starting…" : "Finalizing…", t.text2);
    if (live || view_ == View::settings || !meetings_.list().empty()) {  // The empty page has its own button.
        const std::string_view label  = !live ? "Record" : ui.size().w < 760 ? "Stop" : "Stop & transcribe";
        const Rect             button = r.cut_right(Ui::button_width(label));
        r.cut_right(12);
        if (live) {
            const int64_t     ms    = now->length_ms(actions_.now_ms());
            const std::string time  = meeting_time(ms);
            const Rect        timer = r.cut_right(static_cast<float>(time.size()) * 7.4f + 2);
            c.text(timer.moved(0, 0.5f), time, { .size = size::sub, .digits = true }, t.text2, Align::right);
            r.cut_right(6);
            c.fill(r.cut_right(7).centered({ 7, 7 }), t.danger, 3.5f);
            r.cut_right(12);
            // The next second. A new minute also changes the length in the reader.
            const auto area = ui.area(ms / 1000 % 60 == 59 ? Rect{} : timer);
            ui.frame_after(std::chrono::milliseconds(1000 - ms % 1000));
        }
        if (ui.button(button, label)) live ? report(meetings_.stop()) : report(calls_.record());
    }
    note(ui, r, error_, t.danger);
}
// A short text beside the buttons.
void MeetingsPane::note(Ui & ui, Rect r, std::string_view text, Color color) {
    ui.canvas().text(r.moved(0, 0.5f), text, kSub, color, Align::right);
    ui.touch(r, { .label = text, .role = "text", .enabled = false });  // Only for VoiceOver.
}

void MeetingsPane::keys(Ui & ui) {
    if (!ui.handling() || title_ || transcript_.editing()) return;
    const bool narrow = !split_ && pushed_;
    if ((confirm_ || view_ == View::settings || narrow || !query_.empty()) && ui.key(key::escape)) {
        if (confirm_) confirm_ = false;
        else if (view_ == View::settings) open(View::recordings);
        else if (narrow) pushed_ = false;
        else look_for("");
    }
    if (view_ == View::settings || !shown_) return;
    if (ui.command(key::c)) copy(*shown_, Copy::document);
    if ((split_ || narrow) && !shown_->in_progress && !ui.editing() && ui.command(key::backspace)) confirm_ = true;
    if (narrow) return;

    const size_t at = row();
    if (ui.key(key::up) && at > 0) select(at - 1), to_row_ = true;
    if (ui.key(key::down) && at + 1 < count()) select(at + 1), to_row_ = true;
    if (!split_ && ui.key(key::enter)) pushed_ = true;
    if (ui.command(key::f)) take_keys_ = true;
    if (ui.editing()) return;
    if (const std::string text = ui.typed(); !text.empty()) take_keys_ = true, look_for(query_ + text);
}

// --- The list ----------------------------------------------------------------------------------------------------

void MeetingsPane::list(Ui & ui, Rect r) {
    std::string       text  = query_;
    const FieldResult field = search_field(ui, r.cut_top(size::control_h), text, { .placeholder = "Search meetings", .focus = take_keys_ && !title_, .select = false, .max_bytes = 500 });
    if (field.focused && !title_) take_keys_ = false;
    if (field.changed) look_for(text);
    if (field.submitted && !split_ && count()) pushed_ = true;
    if (field.cancelled) ui.focus_none(), look_for("");
    if (calls_.offer()) offer(ui, r.cut_top(70));
    r.cut_top(1);
    r.cut_bottom(8);
    rows(ui, r);
}
void MeetingsPane::offer(Ui & ui, Rect r) {
    r.cut_top(8);
    const float record = Ui::button_width("Record"), later = Ui::button_width("Not now");
    ui.card(r);
    ui.dot({ r.x + 13, r.y + 16 }, ui.theme().danger);
    ui.canvas().text({ r.x + 24, r.y + 8, r.w - 34, 17 }, calls_.offer()->headline(), { .size = size::sub, .weight = Weight::medium }, ui.theme().text);
    const bool yes = ui.button({ r.right() - 18 - later - record, r.y + 32, record, 22 }, "Record", { .tone = Tone::on_card });
    const bool no  = ui.button({ r.right() - 10 - later, r.y + 32, later, 22 }, "Not now");
    if (yes || no) report(calls_.act(yes ? Capsule::Action::record : Capsule::Action::dismiss));
}

void MeetingsPane::rows(Ui & ui, Rect r) {
    const Theme & t = ui.theme();
    if (!count()) return ui.canvas().text({ r.x + 10, r.y + 28, r.w - 20, 18 }, "No matches", kSub, t.text3);
    const Rect    view{ r.x, r.y, r.w + 12, r.h };  // The scroll bar is beside the rows.
    const size_t  on  = row();
    const int64_t now = actions_.now_ms();
    float         top = 0, bottom = 0;  // Of the selected row.
    ScrollState & scroll = ui.scroll_area(view, [&](Rect area) {
        float   y    = area.y + 11;
        int64_t last = -1;
        for (size_t i = 0; i < count(); ++i) {
            const Meeting * m = hits_ ? nullptr : &newest(meetings_.list()[i]);
            if (i == on) top = i ? y - area.y : 0;
            if (const int64_t day = m ? (m->created_at_ms / 1000 + m->utc_offset()) / 86'400 : last; std::exchange(last, day) != day) {
                const Rect label{ r.x + 10, y + (i ? 14 : 1), r.w - 20, 16 };
                if (label.touches(view)) ui.canvas().text(label, day_label(*m, now), { .size = size::caption, .weight = Weight::medium }, t.text3);
                y += i ? 36 : 22;
            }
            const Rect at{ r.x, y, r.w, kRow };
            y += kRow + kRowGap;
            if (i == on) bottom = at.bottom() - area.y;
            if (!at.touches(view)) continue;
            if (m) meeting_row(ui, at, *m, i, i == on);
            else hit_row(ui, at, (*hits_)[i], i, i == on);
        }
        return y - area.y;
    });
    if (std::exchange(to_row_, false)) scroll.reveal(top, bottom);
}
void MeetingsPane::meeting_row(Ui & ui, Rect r, const Meeting & m, size_t i, bool on) {
    const Theme & t       = ui.theme();
    Canvas &      c       = ui.canvas();
    const auto    s       = ui.scope(m.id);
    const bool    done    = copied(m.id, Copy::document), open = !split_ && (on || done || ui.hovers(r));  // Shows its actions.
    Rect          actions = { r.right() - 106, r.y + 27, 96, 22 };
    const Touch   touch   = ui.touch(r, { .label = m.shown_title(), .value = on ? "1" : "0", .role = "row", .enabled = !(open && ui.hovers(actions)) });
    if (on || ui.hovers(r)) c.fill(r, on ? t.list_selection : t.row_hover, 8);
    app_tile(ui, { r.x + 10, r.y + 9, 22, 22 }, 5, m.app, on);

    constexpr Font    small{ .size = size::caption, .digits = true };
    const std::string clock = clock_label(m.created_at_ms, m.utc_offset());
    const float       left = r.x + 42, right = r.right() - 10, w = text_width(clock, small) + 2;
    const bool        alarm = m.status == MeetingStatus::failed || m.status == MeetingStatus::recording || m.status == MeetingStatus::starting;
    c.text({ left, r.y + 9, right - w - 10 - left, 19 }, m.shown_title(), { .size = 13.5f, .weight = Weight::semibold }, t.text);
    c.text({ right - w, r.y + 10.5f, w, 16 }, clock, small, on ? t.text2 : t.text3, Align::right);
    c.text({ left, r.y + 30, right - left - (open ? 100 : 0), 16 }, state_line(m, actions_.now_ms()), kSub, alarm ? t.danger : t.text2);
    if (open) {
        // From the right to the left.
        const auto icon = [&](std::string_view symbol, std::string_view label, Color color) { return ui.icon_button(actions.cut_right(24), symbol, { .tooltip = label, .color = color }); };
        const bool read = icon("chevron.right", "Open", t.text2), copies = icon(done ? "checkmark" : "doc.on.doc", "Copy Markdown", done ? t.ok : t.text2);
        const bool file = icon("folder", "Show in Finder", t.text2), trash = !m.in_progress && icon("trash", "Move to Trash", t.text2);
        if (read || copies || file || trash) select(i);
        if (copies) copy(m, Copy::document);
        if (file) show_file(m);
        if (read || trash) pushed_ = true;
        if (trash) confirm_ = true;
    }
    if (!touch.clicked) return;
    if (on && !split_) pushed_ = true;
    else select(i);
}
void MeetingsPane::hit_row(Ui & ui, Rect r, const MeetingHit & hit, size_t i, bool on) {
    const Theme & t     = ui.theme();
    Canvas &      c     = ui.canvas();
    const auto    s     = ui.scope(i);
    const auto    title = std::format("{} · {}", hit.title, hit.speaker);
    const Touch   touch = ui.touch(r, { .label = title, .value = on ? "1" : "0", .role = "row" });
    const float   left = r.x + 10, right = r.right() - 10;
    if (on || touch.hover) c.fill(r, on ? t.list_selection : t.row_hover, 8);
    c.text({ left, r.y + 9, right - 62 - left, 19 }, title, { .size = 13.5f, .weight = Weight::semibold }, t.text);
    c.text({ right - 54, r.y + 10.5f, 54, 16 }, meeting_time(hit.start_ms), { .size = size::caption, .digits = true }, t.text3, Align::right);
    c.text({ left, r.y + 30, right - left, 16 }, hit.snippet, kSub, t.text2);
    if (touch.clicked) select(i), pushed_ = !split_;
}

}  // namespace cex
