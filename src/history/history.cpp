#include "history.hpp"

#include "../base/text.hpp"
#include "../models/model_file.hpp"
#include "../system/clipboard.hpp"

#include <ranges>

namespace cex {
using namespace ui;

namespace {

constexpr float            kSplit = 780, kWidest = 1120;  // The window with two columns, and the widest page.
constexpr float            kRow = size::tall_row, kEdge = 4, kBar = 65, kLine = 20;
constexpr float            kGap = 8, kSmall = 22;  // Between two buttons, and the height of the buttons in the bar.
constexpr Font             kText{ .size = 13.5f, .weight = Weight::medium }, kGone{ .size = 13.5f }, kRaw{ .size = size::control };
constexpr Font             kSub{ .size = size::sub }, kCaption{ .size = size::caption, .weight = Weight::medium };
constexpr std::string_view kModes[] = { "Final", "Raw", "Diff" }, kKeep[] = { "Off", "24h", "7d", "30d", "Forever" };
constexpr std::string_view kCopied = "Copied to clipboard";

std::string count(uint64_t n, std::string_view one, std::string_view ending = "s") { return std::format("{} {}{}", n, one, n == 1 ? "" : ending); }
std::string seconds(uint32_t ms) { return std::format("{}.{} s", (ms + 50) / 1000, (ms + 50) / 100 % 10); }

// Why there is no final text. An error keeps the recording. After a cancel, only the words of the speech model are there.
std::string_view gone(const Entry & e) { return !trim(e.text).empty() ? "" : !e.audio.empty() ? "Failed" : !trim(e.raw).empty() ? "Cancelled" : ""; }
bool edited(const Entry & e) { return !trim(e.text).empty() && !trim(e.raw).empty() && trim(e.text) != trim(e.raw); }

// Puts buttons into the right side of an area, one after the other.
Rect cut_button(Rect & r, float width, float height) {
    const Rect at = r.at_right({ width, height });
    r.cut_right(width + kGap);
    return at;
}

// Draws the words in lines and returns the height. A changed word is on a tinted pill.
float draw_words(Ui & ui, std::span<const DiffWord> words, Rect r) {
    constexpr float kPad = 3, kSpace = 4;
    const Theme &   t = ui.theme();
    Canvas &        c = ui.canvas();
    float           x = r.x, y = r.y;
    for (const auto & [change, word] : words) {
        const bool  same = change == Change::same, gone = change == Change::removed;
        const Font  font = gone ? kGone : kText;
        const float pad = same ? 0 : kPad, w = std::min(std::ceil(text_width(word, font)) + 2 * pad, r.w);
        if (x > r.x && x + w > r.right()) x = r.x, y += kLine;
        const Color ink = same ? t.text : gone ? t.removed : t.added;
        if (!same) c.fill({ x, y + 0.75f, w, kLine - 1.5f }, gone ? t.removed_fill : t.added_fill, 4);
        c.text({ x + pad, y, w - 2 * pad + 1, kLine + 1 }, word, font, ink);
        if (gone) c.fill({ x + kPad + 0.5f, y + kLine / 2 + 0.5f, w - 2 * kPad - 1, 1 }, fade(ink, 0.8f));
        x += w + kSpace;
    }
    return y + kLine - r.y;
}

}  // namespace

FilePanel audio_panel() {
    const auto & types = FileTranscriber::kTypes;
    return { .title = "Transcribe Audio File", .button = {}, .name = {}, .folder = {}, .types = { std::begin(types), std::end(types) }, .many = true };
}

HistoryPane::HistoryPane(HistoryStore & store, SettingsStore & settings, FileTranscriber & files, Player & player, HistoryActions actions)
    : store_(store), settings_(settings), files_(files), player_(player), actions_(std::move(actions)) {}
HistoryPane::~HistoryPane() { stop(); }

// --- The state ----------------------------------------------------------------------------------------------------

void HistoryPane::shown() {
    // A signal can come while the page reads an entry, so the page opens the new file in the next pass.
    connections_ = { store_.changed.connect([this] { stale_ = true, redraw(); }), files_.changed.connect([this] { redraw(); }),
                     files_.note.connect([this](const std::string & note) { say(note); }), player_.changed.connect([this] {
                         if (!player_.playing()) playing_ = 0;
                         redraw();
                     }) };
    stale_ = true;
    refresh();
}
void HistoryPane::hidden() {
    connections_ = {};
    history_     = {};
    rows_        = {};
    document_.reset();
    note_.clear();
    confirm_ = searching_ = false;
}

void HistoryPane::load() {
    auto now = store_.open();
    history_ = now ? std::move(*now) : History();
    if (!now) note_ = now.error().message;
    if (auto problem = store_.take_problem(); !problem.empty()) note_ = std::move(problem);
    const auto old = store_.unreadable();
    unreadable_    = old.empty() ? "" : old.back().name;
    rows_           = history_.places(query_);
    const auto same = std::ranges::find(rows_, id_, [&](uint64_t place) { return history_.at(place).id; });
    select(same != rows_.end() ? static_cast<size_t>(same - rows_.begin()) : std::min(selected_, std::max<size_t>(rows_.size(), 1) - 1));
}
void HistoryPane::search() {
    ++queries_;
    note_.clear();
    rows_ = history_.places(query_);
    select(0);
}
void HistoryPane::select(size_t row) {
    selected_ = row;
    id_       = row < rows_.size() ? history_.at(rows_[row]).id : 0;
    document_.reset();
}
void HistoryPane::choose(size_t row) {
    if (row != selected_) select(row);
    note_.clear();
}
void HistoryPane::set_mode(Ui & ui, Mode mode) {
    mode_ = mode;
    document_.reset();
    if (settings_->haptics) ui.haptic();
}
void HistoryPane::say(std::string note) {
    note_ = std::move(note);
    redraw();
}

const std::string & HistoryPane::app(std::string_view id) {
    if (const auto known = apps_.find(id); known != apps_.end()) return known->second;
    return apps_.emplace(id, id.empty() ? "Terminal" : app_name(std::string(id))).first->second;
}
std::string HistoryPane::status() const {
    if (auto files = files_.status(); !files.empty()) return files;
    const auto all = history_.totals();
    if (note_.empty() && !unreadable_.empty()) return std::format("Cex could not read the old history: {}", unreadable_);
    if (!note_.empty() || !all.entries) return note_;
    if (!trim(query_).empty()) return std::format("{}  ·  {} total", count(rows_.size(), "match", "es"), count(all.entries, "transcript"));
    if (!settings_->history_stats_strip) return {};
    std::string out = std::format("{}  ·  {}", count(all.entries, "transcript"), count(all.words, "word"));
    if (const auto wpm = all.words_per_minute()) out += std::format("  ·  {} wpm", wpm);
    if (const auto minutes = all.seconds_saved(settings_->typing_wpm) / 60) out += std::format("  ·  {} min saved", minutes);
    return out;
}

std::vector<Findable> HistoryPane::find(std::string_view query) const {
    std::vector<Findable> out;
    const size_t          most    = trim(query).empty() ? 4 : 12;
    const auto            history = store_.open();
    if (history) history->search(query, [&](const Entry & e) {
        if (!trim(e.text).empty()) out.push_back({ one_line(cut(e.text, 256), 64), "History", "text.quote", {}, [this, id = e.id] { wanted_ = id; }, true });
        return out.size() < most;
    });
    return out;
}

// --- The actions of a dictation -----------------------------------------------------------------------------------

std::string_view HistoryPane::text(const Entry & e) const { return !gone(e).empty() || (mode_ == Mode::raw && !e.raw.empty()) ? e.raw : e.text; }

void HistoryPane::copy(Ui & ui, const Entry & e) {
    clipboard::copy(text(e));
    copied_ = e.id;
    say(std::string(kCopied));
    copied_end_ = Timer::once(1200ms, [this] {
        copied_ = 0;
        if (note_ == kCopied) note_.clear();
        redraw();
    });
    if (settings_->haptics) ui.haptic();
}
void HistoryPane::play(const Entry & e) {
    if (playing_ == e.id) return stop();
    const std::string path = store_.recording(e);
    if (path.empty() || !actions_.play(player_, path)) return say("Playback unavailable");
    playing_ = e.id;
}
void HistoryPane::stop() {
    if (std::exchange(playing_, 0)) player_.stop();
}
void HistoryPane::transcribe(const Entry & e) {
    if (std::exchange(busy_, true)) return;
    say("Re-transcribing…");
    actions_.transcribe(e.id, [this, alive = alive_.weak()](const Result<uint32_t> & ms) {
        if (alive.expired()) return;
        busy_ = false;
        say(ms ? std::format("Re-transcribed ({} ms)", *ms) : "Re-transcribe failed");
    });
}
void HistoryPane::undo(const Entry & e) { say(store_.undo(e.id) ? "Restored previous transcript" : "Undo failed"); }
void HistoryPane::remove(const Entry & e) {
    if (playing_ == e.id) stop();
    const auto done = store_.remove(e.id);
    say(done ? "Deleted 1 transcript" : std::format("Could not delete transcript: {}", done.error().message));
}
void HistoryPane::clear() {
    stop();
    const auto done = store_.clear();
    say(done ? std::format("Cleared {}", count(history_.totals().entries, "transcript")) : std::format("Could not clear history: {}", done.error().message));
}

// --- The page -----------------------------------------------------------------------------------------------------

void HistoryPane::draw(Ui & ui, Rect page) {
    if (const auto id = std::exchange(wanted_, {})) {
        query_.clear();
        id_    = *id;
        stale_ = to_row_ = true;
    }
    if (std::exchange(stale_, false)) load();

    const Theme & t     = ui.theme();
    const bool    split = ui.size().w >= kSplit;
    const Rect    pane  = page_column(page, split ? kWidest : size::max_column);
    const float   top = page.y + size::header + 16, line = page.bottom() - kBar;
    page_header(ui, page, "History", split ? kWidest : size::max_column);
    header(ui, { pane.x, page.y, pane.w, size::header }, split);

    const auto fix = actions_.correction();
    Rect       body{ pane.x, top, pane.w, line - kGap - top };
    Rect       room{ page.x, page.y + size::header, page.w, line - page.y - size::header };  // For the empty page.
    if (split) {
        Rect left = body.cut_left(std::clamp(body.w * 0.44f, 250.f, 360.f));
        body.cut_left(32);
        ui.canvas().hairline(page.x + 0.5f, line, page.w - 1, t.divider);
        if (searching_ || !query_.empty() || history_.totals().entries) {
            field(ui, left.cut_top(28), "Search history");
            left.cut_top(kGap);
            modes(ui, left.cut_top(26));
            left.cut_top(10 - kEdge);
            room = { room.x, left.y + kEdge, room.w, line - left.y - kEdge };
        }
        if (!rows_.empty()) {
            ui.canvas().fill({ std::round(left.right() + 16), page.y + size::header, 0.5f, line - page.y - size::header }, t.divider);
            list(ui, left, true);
        }
    }
    if (fix) {
        suggestion(ui, body.cut_top(36), *fix);
        body.cut_top(kGap);
    }
    if (rows_.empty()) empty(ui, room);
    else if (split) details(ui, body, history_.at(rows_[selected_]));
    else list(ui, { body.x, body.y, body.w, std::min(static_cast<float>(rows_.size()) * kRow + 2 * kEdge, body.h) }, false);
    bar(ui, { pane.x, line, pane.w, kBar });
    keys(ui);
    ui.frame_after(60s);  // The dictations become older.
}

void HistoryPane::keys(Ui & ui) {
    if (ui.command(key::f)) searching_ = true, typed_ = false;
    if ((confirm_ || !query_.empty()) && ui.key(key::escape)) {
        if (!std::exchange(confirm_, false)) query_.clear(), search();
    }
    if (!rows_.empty()) {
        const Entry e     = history_.at(rows_[selected_]);
        const bool  sound = !e.audio.empty();
        if (ui.key(key::enter) || ui.command(key::c)) copy(ui, e);
        if (ui.command(key::d)) set_mode(ui, static_cast<Mode>((static_cast<int>(mode_) + 1) % 3));
        if (sound && !e.can_undo() && ui.command(key::r)) transcribe(e);
        if (e.can_undo() && ui.command(key::z)) undo(e);
        // In a query, this key deletes the text before the caret.
        if ((query_.empty() || !ui.editing()) && ui.command(key::backspace)) remove(e);
        if (query_.empty() && ui.key(key::space) && sound) play(e);
    }
    // Each other key writes into the search field.
    if (std::string more = ui.command(key::v) ? one_line(clipboard::text(), 200) : ui.typed(); !more.empty()) {
        query_ += more;
        searching_ = typed_ = true;
        search();
    }
}

void HistoryPane::header(Ui & ui, Rect r, bool split) {
    const float left = r.x + 72;
    if (!split) {
        field(ui, cut_button(r, std::clamp(r.w - 226, 110.f, 190.f), size::control_h), "Search");
        const int mode = static_cast<int>(mode_);
        if (ui.button(cut_button(r, 54, size::control_h), kModes[mode])) set_mode(ui, static_cast<Mode>((mode + 1) % 3));
    }
    const Rect at = cut_button(r, Ui::button_width("File…", "waveform"), size::control_h);
    if (at.x < left || !ui.button(at, "File…", { .symbol = "waveform" })) return;
    // The panel has its own event loop, so it opens after this pass.
    on_main([&files = files_, choose_files = actions_.choose_files] {
        if (const auto paths = choose_files(audio_panel()); !paths.empty()) files.add(paths);
    });
}

void HistoryPane::field(Ui & ui, Rect r, std::string_view placeholder) {
    const FieldResult f = search_field(ui, r, query_, { .placeholder = placeholder, .focus = searching_, .select = !typed_, .max_bytes = 512 });
    if (f.changed) search();
    if (f.submitted && !rows_.empty()) copy(ui, history_.at(rows_[selected_]));
    if (f.cancelled && !std::exchange(confirm_, false)) {
        ui.focus_none();
        if (!query_.empty()) query_.clear(), search();
    }
    if (f.focused) searching_ = false;
}

void HistoryPane::modes(Ui & ui, Rect r) {
    const Theme & t = ui.theme();
    ui.canvas().fill({ r.x, r.bottom() - 1, r.w, 1 }, t.divider);
    float x = r.x - 2;
    for (int i = 0; i < 3; ++i) {
        const Rect  at{ x, r.y, std::ceil(text_width(kModes[i], kCaption)) + 4, r.h };
        const bool  on    = i == static_cast<int>(mode_);
        const Touch touch = ui.touch(at.inset(-4), { .label = kModes[i], .value = on ? "1" : "0", .role = "tab" });
        ui.canvas().text({ at.x, at.y, at.w, at.h - 2 }, kModes[i], kCaption, on || touch.hover ? t.text : t.text2, Align::center);
        if (on) ui.canvas().fill({ at.x + 2, at.bottom() - 2, at.w - 4, 2 }, t.accent_ink, 1);
        if (touch.clicked && !on) set_mode(ui, static_cast<Mode>(i));
        x += at.w + 16;
    }
}

// --- The list -----------------------------------------------------------------------------------------------------

void HistoryPane::list(Ui & ui, Rect r, bool split) {
    if (!split) ui.card(r);
    // The scroll bar is in the space beside the rows.
    const Rect    view   = split ? Rect{ r.x, r.y, r.w + 14, r.h } : r.inset(1);
    const auto    query  = ui.scope(queries_);
    ScrollState & scroll = ui.scroll_area(view, [&](Rect in) {
        const float top = r.y + kEdge + in.y - view.y;
        const auto  row_at = [&](float y) { return static_cast<size_t>(std::clamp((y - top) / kRow, 0.f, static_cast<float>(rows_.size()))); };
        for (size_t i = row_at(view.y), end = std::min(row_at(view.bottom()) + 1, rows_.size()); i < end; ++i)
            row(ui, i, { r.x, top + static_cast<float>(i) * kRow, r.w, kRow }, split);
        return static_cast<float>(rows_.size()) * kRow + 2 * (r.y + kEdge - view.y);
    });

    const auto now = static_cast<ptrdiff_t>(selected_), last = std::ssize(rows_) - 1, page = std::max<ptrdiff_t>(static_cast<ptrdiff_t>(view.h / kRow) - 1, 1);
    const std::pair<KeyCode, ptrdiff_t> steps[] = { { key::up, now - 1 }, { key::down, now + 1 }, { key::page_up, now - page }, { key::page_down, now + page }, { key::home, 0 }, { key::end, last } };
    for (const auto & [k, to] : steps)
        if (ui.key(k)) choose(static_cast<size_t>(std::clamp<ptrdiff_t>(to, 0, last))), to_row_ = true;
    if (std::exchange(to_row_, false)) {
        scroll.reveal(static_cast<float>(selected_) * kRow, static_cast<float>(selected_ + 1) * kRow + 2 * kEdge, 0);
        ui.frame_after(0ms);
    }
}

void HistoryPane::row(Ui & ui, size_t i, Rect r, bool split) {
    const Theme & t  = ui.theme();
    Canvas &      c  = ui.canvas();
    const Entry   e  = history_.at(rows_[i]);
    const auto    id = ui.scope(static_cast<uint64_t>(e.id));
    const Rect    pill = split ? r.inset(0, 1) : r.inset(kEdge, 0);
    const bool    on = i == selected_, hot = ui.hovers(r), acts = !split && (on || hot || copied_ == e.id);
    Rect          in = split ? r.inset(12, 0) : r.inset(size::row_pad, 0);
    std::string   title;
    if (c.shows(r)) {
        if (on || hot) c.fill(pill, on ? t.list_selection : t.row_hover, split ? 8 : size::badge_radius);
        else if (!split && i + 1 < rows_.size() && i + 1 != selected_ && !ui.hovers(r.moved(0, kRow))) c.hairline(in.x, r.bottom(), in.w, t.separator);
        const auto why = gone(e);
        title          = one_line(cut(text(e), 600), 200);
        if (title.empty() && !why.empty()) title = "(No text)";
        c.text({ in.x, r.y + 9, in.w - 70, 18 }, title, {}, t.text);
        c.text(Rect{ in.right() - 62, r.y + 10.5f, 62, 16 }, age(e.created_ms, now_ms()), { .size = size::micro, .digits = true }, on ? t.text2 : t.text3, Align::right);

        const std::string & name = app(e.app);
        std::string         more;
        if (split) more = std::format("Dictation · {}{}", why.empty() ? name : why, mode_ == Mode::diff && edited(e) ? " · Edited" : "");
        else if (!why.empty()) more = std::format("{}  ·  {}", name, why);
        else more = std::format("{}  ·  {}  ·  {}{}", name, count(e.words, "word"), seconds(e.audio_ms), e.asr_ms ? std::format("  ·  {} ms", e.asr_ms) : "");
        c.text({ in.x, r.y + 30, in.w - (!acts ? 0 : e.audio.empty() && !e.can_undo() ? 60 : 108), 16 }, more, { .size = size::caption }, t.text2);
    }
    if (acts) buttons(ui, e, { in.right() - 19, r.y + 27, size::icon_hit, kSmall }, size::icon_hit);
    const Touch touch = ui.touch(r, { .label = title, .value = on ? "1" : "0", .role = "row" });
    if (touch.clicked || (ui.handling() && touch.press)) choose(i);
}

// From the right to the left.
void HistoryPane::buttons(Ui & ui, const Entry & e, Rect at, float step) {
    const Theme & t      = ui.theme();
    const bool    sound  = !e.audio.empty(), copied = copied_ == e.id, plays = playing_ == e.id;
    const auto    button = [&](std::string_view symbol, std::string_view tooltip, Color color, Here here = {}) {
        return ui.icon_button(std::exchange(at, at.moved(-step, 0)), symbol, { .tooltip = tooltip, .color = color }, here);
    };
    if (button("trash", "Delete", t.text2)) remove(e);
    if (button(copied ? "checkmark" : "doc.on.doc", "Copy", copied ? t.ok : t.text2)) copy(ui, e);
    if (sound && button(plays ? "stop.fill" : "play.fill", plays ? "Stop" : "Play", plays ? t.link() : t.text2)) play(e);
    if (e.can_undo()) {
        if (button("arrow.uturn.backward", "Undo", t.text2)) undo(e);
    } else if (sound && button("arrow.clockwise", "Transcribe again", t.text2)) {
        transcribe(e);
    }
}

// --- The selected dictation ---------------------------------------------------------------------------------------

void HistoryPane::details(Ui & ui, Rect r, const Entry & e) {
    const Theme &     t    = ui.theme();
    const auto        why  = gone(e);
    const std::string when = age(e.created_ms, now_ms());
    if (why.empty()) ui.title({ r.x, r.y, r.w - 116, 23 }, "Dictation");
    else ui.canvas().text({ r.x, r.y, r.w - 116, 23 }, why, { .size = size::title, .weight = Weight::semibold }, t.warning);
    ui.canvas().text({ r.x, r.y + 24, r.w - 116, 16 }, when.empty() ? app(e.app) : when, kSub, t.text2);
    buttons(ui, e, { r.right() - 19, r.y - 0.5f, size::icon_hit, size::icon_hit }, size::icon_hit + 4);
    r.cut_top(54);
    const auto id = ui.scope(static_cast<uint64_t>(e.id) << 2 | static_cast<uint64_t>(mode_));
    ui.scroll_area({ r.x - kEdge, r.y, r.w + kEdge + 14, r.h }, [&](Rect in) { return document(ui, { r.x, in.y, r.w, r.h }, e); });
}

float HistoryPane::document(Ui & ui, Rect r, const Entry & e) {
    const Theme & t = ui.theme();
    Canvas &      c = ui.canvas();
    if (!document_ || document_->width != r.w || document_->ink != t.text) {
        const std::string_view shown = trim(text(e)), empty = gone(e).empty() ? "(Empty transcript)" : "The recording did not become text. Transcribe it again.";
        document_.emplace(Document{ r.w, t.text, shown.empty() ? TextBlock(empty, kGone, t.text3, r.w, kLine) : TextBlock(shown, kText, t.text, r.w, kLine), {}, {} });
        if (mode_ == Mode::diff && gone(e).empty()) document_->words = word_diff(e.raw, e.text);
        if (mode_ != Mode::raw && edited(e)) document_->raw.emplace(trim(e.raw), kRaw, t.text2, r.w, 18.f);
    }
    const Document & d = *document_;
    float            y = r.y + kEdge;
    if (d.words.empty()) c.text(Point{ r.x, y }, d.text), y += d.text.size().h;
    else y += draw_words(ui, d.words, { r.x, y, r.w, 0 });
    if (d.raw) {
        c.text({ r.x, y + 20, r.w, 16 }, "Raw transcript", kCaption, t.text2);
        c.text(Point{ r.x, y + 40 }, *d.raw);
        y += 40 + d.raw->size().h;
    }
    y += 20;

    std::vector<std::pair<std::string_view, std::string>> facts{ { "Application", app(e.app) } };
    facts.emplace_back("Processing", e.cleanup_ms ? std::format("Cleanup v3 · {} ms", e.cleanup_ms) : edited(e) ? "Cleaned" : "Direct");
    if (!e.model.empty()) facts.emplace_back("Speech model", name_from_file(e.model));
    if (e.asr_ms) facts.emplace_back("Latency", std::format("{} ms", e.asr_ms));
    facts.emplace_back("Duration", (e.audio_ms ? seconds(e.audio_ms) + " · " : "") + count(e.words, "word"));
    if (!e.audio.empty()) facts.emplace_back("Recording", e.audio_bytes ? file_size_label(static_cast<int64_t>(e.audio_bytes)) : "Saved");
    for (bool first = true; const auto & [name, value] : facts) {
        if (!std::exchange(first, false)) c.hairline(r.x, y, r.w, t.separator);
        c.text({ r.x, y, 110, 35 }, name, kSub, t.text2);
        c.text({ r.x + 118, y, r.w - 118, 35 }, value, { .size = size::sub, .weight = Weight::medium }, t.text);
        y += 34;
    }
    return y + 12 - r.y;
}

void HistoryPane::suggestion(Ui & ui, Rect r, const Correction & fix) {
    ui.card(r);
    Rect       in  = r.inset(size::row_pad, 0);
    const bool no  = ui.button(cut_button(in, Ui::button_width("Dismiss"), kSmall), "Dismiss");
    const bool add = ui.button(cut_button(in, Ui::button_width("Add"), kSmall), "Add", { .tone = Tone::on_card });
    ui.canvas().text({ in.x, in.y, in.w, in.h + 1 }, std::format("Add “{}” → “{}” to Vocabulary?", fix.wrong, fix.right), kSub, ui.theme().text);
    if (add) {
        const auto saved = settings_.update([&](Settings & s) {
            std::erase_if(s.replacements, [&](const Replacement & old) { return lower(old.find) == lower(fix.wrong); });
            s.replacements.push_back({ .find = fix.wrong, .with = fix.right, .whole_word = true });
        });
        if (!saved) return say(saved.error().message);
        say(std::format("Added “{}” → “{}”", fix.wrong, fix.right));
        if (settings_->haptics) ui.haptic();
    }
    if (add || no) actions_.forget_correction();
}

void HistoryPane::empty(Ui & ui, Rect r) {
    const bool  none = query_.empty(), import = none && can_import_;
    r = r.moved(0, import ? -8 : 12);
    if (!none) return ui.empty_state(r, "magnifyingglass", "No matches", "Check the spelling or try a different search.");
    ui.empty_state(r, "waveform", "No transcripts yet", settings_->hotkey.label() + " in any app.");
    const float w = Ui::button_width("Import from Hex") + 12;
    if (!import || !ui.button({ r.center().x - w / 2, r.center().y + 56, w, size::control_h }, "Import from Hex")) return;
    actions_.import_hex([this, alive = alive_.weak()](const std::string & note) {
        if (!alive.expired()) refresh(), say(note);
    });
}

// --- The bar at the bottom ----------------------------------------------------------------------------------------

void HistoryPane::bar(Ui & ui, Rect r) {
    const Theme &  t   = ui.theme();
    Canvas &       c   = ui.canvas();
    const uint64_t all = history_.totals().entries;
    Rect           info{ r.x, r.y + 5, r.w, 17 }, line{ r.x, r.y + 30, r.w, kSmall };
    if (confirm_) {
        const bool yes = ui.button(cut_button(line, Ui::button_width("Clear"), kSmall), "Clear", { .tone = Tone::danger });
        const bool no  = ui.button(cut_button(line, Ui::button_width("Cancel"), kSmall), "Cancel");
        c.text({ line.x, line.y, line.w, line.h + 1 }, std::format("Delete {} permanently?", all ? count(all, "transcript") : "the old history"), kSub, t.text);
        if (yes) clear();
        if (yes || no) confirm_ = false;
        return;
    }
    if ((all || !unreadable_.empty()) && ui.button(cut_button(line, Ui::button_width("Clear…"), kSmall), "Clear…")) confirm_ = true, note_.clear();
    c.text({ line.x, line.y, 38, line.h + 1 }, "Keep", { .size = size::sub, .weight = Weight::medium }, t.text2);
    if (const auto i = ui.segments({ line.x + 38, line.y, Ui::segments_width(kKeep), line.h }, kKeep, static_cast<int>(settings_->history_retention), "Keep"))
        if (const auto saved = settings_.update([&](Settings & s) { s.history_retention = static_cast<Retention>(*i); }); !saved) say(saved.error().message);
    if (files_.working() && ui.button(cut_button(info, Ui::button_width("Cancel"), 20), "Cancel")) files_.cancel();
    const std::string now = status();
    if (!now.empty()) ui.touch(info, { .label = now, .role = "text", .enabled = false });  // Only for VoiceOver.
    c.text(info, now, { .size = size::micro, .digits = true }, t.text2);
}

}  // namespace cex
