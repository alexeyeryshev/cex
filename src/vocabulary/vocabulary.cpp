#include "vocabulary.hpp"

#include "../base/files.hpp"
#include "../base/text.hpp"
#include "../text/vocabulary.hpp"

namespace cex {
using namespace ui;

namespace {

using List  = VocabularyPane::List;
using Entry = VocabularyPane::Entry;

struct Texts {
    std::string_view heading, hint, left, right, blank, empty, example, editing, failed, unit = {};
};
constexpr std::string_view kLists[] = { "Terms", "Replacements", "Snippets" };
constexpr Texts            kTexts[] = {
    { .heading = "Vocabulary terms", .hint = "Add a name or term, plus any spellings it gets mistaken for.", .left = "Term", .right = "Sounds like (comma-separated)", .blank = "No other spellings",
      .empty = "No vocabulary terms yet", .example = "Add names and jargon, or import a CSV or .hexwords file.", .editing = "Editing term", .failed = "Could not save vocabulary terms." },
    { .heading = "Replacements", .hint = "Click either side of a replacement to edit it.", .left = "What you say", .right = "What to type", .blank = "Remove phrase",
      .empty = "No replacements yet", .example = "Try “open code” → “OpenCode”", .editing = "Editing replacement", .failed = "Could not save replacements. Try again.", .unit = "rule" },
    { .heading = "Spoken snippets", .hint = "Say a short phrase to insert a longer passage.", .left = "Say this", .right = "Insert this", .blank = "Remove phrase",
      .empty = "No snippets yet", .example = "Try “my email” → “name@example.com”", .editing = "Editing snippet", .failed = "Could not save snippets. Try again.", .unit = "snippet" },
};
const Texts & texts(List list) { return kTexts[std::to_underlying(list)]; }

// --- The entries of the settings as text ---

decltype(auto) with_list(auto & settings, List list, const auto & f) {
    if (list == List::terms) return f(settings.vocabulary);
    if (list == List::snippets) return f(settings.snippets);
    return f(settings.replacements);
}
Entry text_of(const Term & t) { return { t.term, sounds_text(t) }; }
Entry text_of(const Replacement & r) { return { r.find, r.with }; }
Entry text_of(const Snippet & s) { return { s.trigger, s.text }; }

// A row after the last one is a new entry.
void put(std::vector<Term> & terms, size_t row, const Entry & e) {
    const Term term = make_term(e.left, e.right);
    if (row < terms.size()) terms[row] = term;
    else merge_terms(terms, { &term, 1 });
}
void put(std::vector<Replacement> & rules, size_t row, const Entry & e) {
    Replacement & r = row < rules.size() ? rules[row] : rules.emplace_back();
    r.find = e.left, r.with = e.right;
}
void put(std::vector<Snippet> & snippets, size_t row, const Entry & e) { (row < snippets.size() ? snippets[row] : snippets.emplace_back()) = { e.left, e.right }; }

// Two phrases with the same key are one phrase for the app.
std::string key_of(List list, std::string_view phrase) {
    std::string key = lower(list == List::terms ? make_term(phrase).term : trim(phrase));
    while (list == List::snippets && !key.empty() && (is_space(key.back()) || std::string_view(".!?,").contains(key.back()))) key.pop_back();
    return key;
}

struct Problem {
    std::string_view text;
    int              field = 0;  // It gets the keyboard.
};
// Why the list does not take a new text for a row.
std::optional<Problem> check(const Settings & settings, List list, size_t row, const Entry & e) {
    const bool terms = list == List::terms, snippets = list == List::snippets;
    if (e.left.empty()) return Problem{ terms ? "Enter a term to add." : "Enter the phrase you say." };
    if (!terms && (e.left.contains("=>") || (!snippets && e.left.size() > 1 && e.left.starts_with('~')))) return Problem{ "The phrase can’t contain => or start with ~." };
    if (snippets && e.right.empty()) return Problem{ "Enter the text to insert.", 1 };
    const std::string key = key_of(list, e.left);
    if (key.empty()) return Problem{ "Enter a spoken phrase." };
    return with_list(settings, list, [&](const auto & rows) -> std::optional<Problem> {
        bool used = false;
        for (size_t i = 0; i < rows.size() && !used; ++i) used = i != row && key_of(list, text_of(rows[i]).left) == key;
        const bool fresh = row >= rows.size();
        if (used && !terms) return Problem{ "That phrase is already in use. Edit the existing row or use another phrase." };
        if (used && !fresh) return Problem{ "That term already exists." };
        // A rule that has the phrase of a term already, for example from the command line, can keep it.
        if (list == List::replacements && (fresh || key_of(list, text_of(rows[row]).left) != key) && has_phrase(settings.vocabulary, e.left))
            return Problem{ "That phrase is already managed in Terms. Edit it there or use another phrase." };
        if (!used && fresh && terms && rows.size() >= kMaxTerms) return Problem{ texts(list).failed };
        return {};  // A new term that is in the list adds its sounds there.
    });
}

}  // namespace

// --- Files ------------------------------------------------------------------------------------------------------

Result<std::string> import_terms(SettingsStore & settings, const std::string & path) {
    if (!file_exists(path)) return fail("Selected file was not found.");
    const auto text = read_file(path, 4 << 20);
    if (!text) return fail("Could not read file: {}", text.error().message);
    if (!valid_utf8(*text)) return fail("Could not read file: invalid utf-8");

    const std::string type  = extension(path);
    const bool        json  = type == "hexwords" || type == "json" || trim(*text).starts_with('{');
    const auto        terms = json ? parse_hexwords(*text) : parse_csv(*text);
    if (!terms) return std::unexpected(terms.error());
    if (terms->empty()) return fail("No vocabulary terms found in file.");
    const size_t before = settings->vocabulary.size();
    if (!settings.update([&](Settings & s) { merge_terms(s.vocabulary, *terms), remove_doubles(s.replacements, s.vocabulary); })) return fail("{}", texts(List::terms).failed);
    const size_t total = settings->vocabulary.size();
    return std::format("Processed {} term(s) ({} new, {} total)", terms->size(), total - before, total);
}
Result<std::string> export_terms(const Settings & settings, const std::string & path, bool hexwords) {
    const auto type = hexwords ? ".hexwords" : "CSV";
    if (!write_file(path, hexwords ? print_hexwords(settings.vocabulary) : print_csv(settings.vocabulary))) return fail("Could not export {} file.", type);
    return std::format("Exported {} term(s) to {}", settings.vocabulary.size(), type);
}

// --- The page ---------------------------------------------------------------------------------------------------

VocabularyPane::VocabularyPane(SettingsStore & settings, VocabularyServices services)
    : settings_(settings), services_(std::move(services)), on_settings_(settings.changed.connect([this](const Settings &) { term_rules_.reset(); })) {
    if (!services_.save) services_.save = choose_save_path;
    if (!services_.open)
        services_.open = [](const FilePanel & panel) {
            const auto files = choose_files(panel);
            return files.empty() ? std::string() : files[0];
        };
}
size_t VocabularyPane::count() const {
    return with_list(*settings_, list_, [](const auto & rows) { return rows.size(); });
}
Entry VocabularyPane::entry(size_t row) const {
    return with_list(*settings_, list_, [&](const auto & rows) { return text_of(rows[row]); });
}
std::string_view VocabularyPane::hint() {
    if (!note_.empty()) return note_;
    if (edit_) return "Return saves your changes. Escape cancels.";
    if (list_ == List::replacements && !draft().left.empty() && draft().right.empty()) return "Leave the second field empty to remove the phrase.";
    if (list_ == List::replacements && settings_->replacements.empty()) return "Set how a name or phrase should be spelled.";
    return texts(list_).hint;
}

void VocabularyPane::draw(Ui & ui, Rect page) {
    if (std::exchange(tap_, false) && settings_->haptics) ui.haptic();
    header(ui, page);

    const Theme & t = ui.theme();
    const AddBar  bar(page_column(page), true);
    if (edit_) {
        bar.surface(ui);
        ui.canvas().text(bar.area.inset(size::row_pad, 0).moved(0, 0.5f), texts(list_).editing, { .weight = Weight::medium }, t.text);
        const bool cancel = ui.button({ bar.button.x - 68, bar.button.y, 60, bar.button.h }, "Cancel", { .tone = Tone::on_card });
        if (ui.button(bar.button, "Save", { .tone = Tone::on_card })) save(ui);
        else if (cancel) finish(ui);
    } else {
        const FieldResult f = bar.draw(ui, draft(), texts(list_).left, texts(list_).right);
        if (f.changed) note_.clear();
        if (f.submitted) save(ui);
        if (f.cancelled) finish(ui);
    }
    bar.note(ui, hint());

    const float  gap = size::section_gap + 24;
    const Rect   top{ bar.area.x, bar.area.bottom() + gap - 32, bar.area.w, size::control_h };
    const size_t n = count();
    ui.title({ top.x + size::row_pad, top.y + 7.5f, top.w / 2, 20 }, texts(list_).heading, { .size = size::body, .quiet = true });
    if (list_ == List::terms) toolbar(ui, top);
    else if (n) ui.canvas().text({ top.x, top.y + 7.5f, top.w - size::row_pad, 20 }, std::format("{} {}{}", n, texts(list_).unit, n == 1 ? "" : "s"), { .size = size::micro, .digits = true }, t.text3, Align::right);

    const auto    visit  = ui.scope(visit_);
    ScrollState & scroll = bar.list(ui, page, gap, [&](Rect area) { return entries(ui, area, { page.x, top.bottom(), page.w, page.bottom() - top.bottom() }, bar); });
    if (std::exchange(reveal_, false) && edit_) scroll.reveal(size::row * static_cast<float>(edit_->row), size::row * static_cast<float>(edit_->row + 1), 24);
}

void VocabularyPane::header(Ui & ui, Rect page) {
    const Rect  bar    = page_header(ui, page, "");
    const float left   = page_column(page).x;
    const bool  narrow = ui.size().w < 680;
    const auto  label  = narrow ? "Import" : "Import Hex";
    const Rect  import = bar.at_right({ Ui::button_width(label), size::control_h });
    const float w      = Ui::segments_width(kLists);
    const Rect  tabs{ std::min(left + ui.title_width("Vocabulary"), import.x - (narrow ? 4 : 8) - w), import.y, w, import.h };
    ui.title({ left, bar.y, tabs.x - left - 10, bar.h + 1 }, "Vocabulary");
    if (const auto tab = ui.segments(tabs, kLists, std::to_underlying(list_))) open_list(ui, static_cast<List>(*tab));
    if (list_ == List::replacements && services_.import_hex && ui.button(import, label, { .enabled = !importing_ }) && leave_row(ui)) start(import_hex());
}
void VocabularyPane::toolbar(Ui & ui, Rect area) {
    for (const auto & [file, label] : { std::pair(File::hexwords, ".hexwords"), { File::csv, "CSV" }, { File::import, "Import" } }) {
        const auto symbol  = file == File::import ? "square.and.arrow.down" : "square.and.arrow.up";
        const bool clicked = ui.button(area.cut_right(Ui::button_width(label, symbol)), label, { .symbol = symbol });
        area.cut_right(4);
        if (clicked && (file != File::import || leave_row(ui))) use_file(file);
    }
}

float VocabularyPane::entries(Ui & ui, Rect area, Rect view, const AddBar & bar) {
    const size_t n = count();
    if (!n) {
        area.h = empty_list(ui, area, texts(list_).empty, texts(list_).example);
        return area.h + terms_note(ui, area);
    }
    area.h = size::row * static_cast<float>(n);
    ui.card(area);
    std::optional<size_t> deleted;  // The other rows need the list as it is.
    for (size_t i = 0; i < n; ++i) {
        const Rect r{ area.x, area.y + size::row * static_cast<float>(i), area.w, size::row };
        if ((r.touches(view) || (edit_ && edit_->row == i)) && row(ui, r, i, bar)) deleted = i;
    }
    if (deleted && leave_row(ui)) change([&](auto & rows) { rows.erase(rows.begin() + static_cast<ptrdiff_t>(*deleted)); });
    return area.h + terms_note(ui, area);
}
// The terms bring rules too, but only the list of the terms shows them. A click opens it. Returns the height.
float VocabularyPane::terms_note(Ui & ui, Rect card) {
    if (list_ != List::replacements) return 0;
    if (!term_rules_) term_rules_ = count_term_rules(settings_->vocabulary, settings_->replacements);
    if (!*term_rules_) return 0;
    const Rect  r{ card.x + size::row_pad, card.bottom() + 8, card.w - 2 * size::row_pad, 20 };
    const auto  text  = std::format("{} {} from Terms", *term_rules_, count() ? "more" : *term_rules_ == 1 ? "rule" : "rules");
    const Touch touch = ui.touch(r, { .label = "View Terms", .value = text });
    const Color color = touch.hover ? ui.theme().accent_ink : ui.theme().text3;
    ui.canvas().text(r, text, { .size = size::caption }, color);
    ui.canvas().text(r, "View Terms", { .size = size::caption, .weight = Weight::medium }, color, Align::right);
    if (touch.clicked) open_list(ui, List::terms);
    return r.bottom() - card.bottom();
}
bool VocabularyPane::row(Ui & ui, Rect r, size_t i, const AddBar & bar) {
    const auto    s = ui.scope(i);
    const Theme & t = ui.theme();
    Canvas &      c = ui.canvas();
    const Rect    last{ r.right() - 35, r.y + 9, size::icon_hit, size::icon_hit }, first = last.moved(-28, 0);
    const Rect    arrow{ bar.arrow.x, r.center().y - 6, 12, 12 };
    if (i) c.hairline(r.x + 1, r.y, r.w - 2, t.separator);

    if (edit_ && edit_->row == i) {
        const auto in_row = [&](Rect field) { return Rect{ field.x, r.y + 9, field.w, field.h }; };
        ui.hover_pill(r, { .hover = ui.hovers(r) });
        c.symbol(arrow, "arrow.right", size::micro, t.text3, Weight::medium);
        const FieldResult f = edit_->fields.draw(ui, in_row(bar.left), in_row(bar.right), texts(list_).left, list_ == List::replacements ? texts(list_).blank : texts(list_).right);
        const bool        done = ui.icon_button(first, "checkmark.circle.fill", { .tooltip = "Save", .color = t.accent_ink }), cancel = ui.icon_button(last, "xmark", { .tooltip = "Cancel", .color = t.text2 });
        if (f.changed) note_.clear();
        if (f.submitted || done) save(ui);
        else if (f.cancelled || cancel) finish(ui);
        return false;
    }

    const bool  terms = list_ == List::terms;
    const Entry e     = entry(i);
    const Font  font{}, strong{ .weight = Weight::medium };
    const auto  right = e.right.empty() ? std::string(texts(list_).blank) : one_line(e.right, 300);
    // A click on a side of the row opens the field of this side.
    const Touch a = ui.touch({ r.x, r.y, arrow.x - r.x, r.h }, { .label = e.left, .role = "row" }), b = ui.touch({ arrow.x, r.y, first.x - arrow.x, r.h }, { .label = right, .role = "row" });
    const bool  hover = ui.hovers(r);
    ui.hover_pill(r, { .hover = hover, .press = a.press || b.press });
    c.symbol(arrow, "arrow.right", size::micro, t.text3, Weight::medium);
    c.text({ r.x + size::row_pad, r.y + 0.5f, bar.left.right() - r.x - size::row_pad, r.h }, one_line(e.left, 300), terms ? strong : font, terms ? t.text : t.text2);
    c.text({ bar.right.x + 8, r.y + 0.5f, first.x - bar.right.x - 16, r.h }, right, terms ? font : strong, e.right.empty() ? t.text3 : terms ? t.text2 : t.text);
    const bool pencil = ui.icon_button(first, "pencil", { .tooltip = "Edit", .color = hover ? t.text2 : t.text3 });
    const bool trash  = ui.icon_button(last, "trash", { .tooltip = "Delete", .color = hover ? t.text2 : t.text3 });
    if (a.clicked || b.clicked || pencil) open_row(ui, i, a.clicked ? 0 : 1);
    return trash;
}

// --- Changes ----------------------------------------------------------------------------------------------------

void VocabularyPane::open_list(Ui & ui, List list) {
    if (!leave_row(ui)) return;
    list_ = list;
    ++visit_;  // The list starts at its top.
    note_.clear(), tap_ = true;
    draft().focus(ui, 0);
}
void VocabularyPane::open_row(Ui & ui, size_t row, int field) {
    if (!leave_row(ui)) return;
    Entry e = entry(row);
    if ((e.left + e.right).find_first_of("\r\n") != std::string::npos) {
        note_ = "This entry has multiple lines. Edit it with the command line.";
        return;
    }
    note_.clear();
    edit_ = Edit{ row, e, { e.left, e.right } };
    edit_->fields.focus(ui, field);
    reveal_ = true;
}
bool VocabularyPane::leave_row(Ui & ui) {
    if (!edit_) return true;
    if (Entry{ edit_->fields.left, edit_->fields.right } != edit_->before) {
        note_   = "Save or cancel the current edit first.";
        reveal_ = true;
        return false;
    }
    finish(ui);
    return true;
}
void VocabularyPane::finish(Ui & ui) {
    if (edit_) edit_.reset();
    else draft() = {};
    draft().focus(ui, 0);
    note_.clear();
}
bool VocabularyPane::change(const auto & f) {
    tap_ = settings_.update([&](Settings & s) {
        with_list(s, list_, f);
        if (list_ == List::terms) remove_doubles(s.replacements, s.vocabulary);
    }).has_value();
    note_ = tap_ ? "" : texts(list_).failed;
    return tap_;
}
void VocabularyPane::save(Ui & ui) {
    FieldPair &  fields = edit_ ? edit_->fields : draft();
    const size_t row    = edit_ ? edit_->row : count();
    const Entry  e{ std::string(trim(fields.left)), std::string(trim(fields.right)) };
    if (edit_ && (row >= count() || entry(row) != edit_->before)) {
        note_ = list_ == List::terms ? "This term changed elsewhere. Cancel and reopen it." : "This entry changed elsewhere. Cancel and reopen it.";
        return;
    }
    if (const auto problem = check(*settings_, list_, row, e)) {
        note_ = problem->text;
        return fields.focus(ui, problem->field);
    }
    if (!change([&](auto & rows) { put(rows, row, e); })) return;
    finish(ui);
    if (list_ == List::terms) note_ = std::format("Saved term: {}", make_term(e.left).term);
}

Task<> VocabularyPane::import_hex() {
    const auto alive = alive_.weak();
    const auto run   = services_.import_hex;  // The window can close before the end.
    importing_       = true;
    std::string note = co_await run();
    if (alive.expired()) co_return;
    importing_ = false, note_ = std::move(note);
    redraw();
}
void VocabularyPane::use_file(File kind) {
    // A panel of macOS runs its own event loop, so it opens after this pass, and the window can close before its end.
    on_main([this, kind, panels = services_, alive = alive_.weak()] {
        if (alive.expired()) return;
        const std::string path = kind == File::import ? panels.open({ .title = "Import Vocabulary", .types = { "csv", "hexwords", "json" } })
                                 : kind == File::csv  ? panels.save({ .title = "Export Vocabulary CSV", .name = "vocabulary.csv", .types = { "csv" } })
                                                      : panels.save({ .title = "Export Vocabulary (.hexwords)", .name = "vocabulary.hexwords", .types = { "hexwords" } });
        if (path.empty() || alive.expired()) return;
        const auto done = kind == File::import ? import_terms(settings_, path) : export_terms(*settings_, path, kind == File::hexwords);
        note_ = done ? *done : done.error().message;
        tap_  = done.has_value();
        redraw();
    });
}

}  // namespace cex
