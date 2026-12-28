#include "labs/labs.hpp"
#include "main_window.hpp"

namespace cex {
using namespace ui;

namespace {
TestWindow::Make labs() {
    return [](TestWindow & w) { return std::make_unique<LabsPane>(w.settings); };
}
// The settings in the pictures of Hex 4.
void demo(TestWindow & w) {
    (void) w.settings.update([](Settings & s) {
        s.keep_on_clipboard = s.unload_idle = s.tech_words_enabled = s.strip_trailing_period = s.signature_enabled = true;
        s.signature_text = "— sent with Blood Hex";
    });
}
}  // namespace

TEST("each switch of the Labs page changes its setting") {
    TestWindow w({ { Tab::labs, labs() } }, { .size = { 880, 2000 } });
    const std::pair<const char *, bool Settings::*> rows[] = {
        { "Keep on clipboard", &Settings::keep_on_clipboard }, { "Copy only", &Settings::copy_only }, { "Return to starting app", &Settings::return_to_app },
        { "Stop tap immediately", &Settings::toggle_stop_immediately }, { "Cancel in any phase", &Settings::cancel_any_mode }, { "Keep cancelled words", &Settings::keep_cancelled_words },
        { "Unload model when idle", &Settings::unload_idle }, { "Hide menu bar icon", &Settings::hide_menu_bar_icon }, { "Spoken formatting", &Settings::spoken_formatting_enabled },
        { "Spoken symbols", &Settings::spoken_symbols_enabled }, { "Hands-free stop phrase", &Settings::stop_phrase_enabled }, { "Remove filler words", &Settings::filler_words_enabled },
        { "Tech word casing", &Settings::tech_words_enabled }, { "Strip trailing period", &Settings::strip_trailing_period }, { "Append signature", &Settings::signature_enabled },
        { "Keep signature on same line", &Settings::signature_same_line }, { "Clipboard phrase", &Settings::clipboard_phrase_enabled }, { "History stats strip", &Settings::history_stats_strip },
        { "Exclude dictation from meetings", &Settings::meeting_exclude_dictation }, { "Hide meeting menu bar indicator", &Settings::hide_meeting_menu_bar_timer },
        { "Auto-close quick access cards", &Settings::screenshot_auto_close }, { "Confirm quick access delete", &Settings::confirm_quick_access_delete },
    };
    for (const auto & [title, on] : rows) {
        const Settings before = *w.settings;
        CHECK(w.stage.press(title));
        CHECK((*w.settings).*on != before.*on);
    }
    CHECK(w.stage.press("Idle timeout: 60m") && w.settings->unload_idle_minutes == 60);
    CHECK(w.stage.press("stop dictation") && w.settings->stop_phrase_text == "end dictation");
    for (int i = 0; i < 3; ++i) w.stage.press(w.settings->stop_phrase_text);
    CHECK_EQ(w.settings->stop_phrase_text, "stop dictation");
    CHECK(w.stage.press("Reset") && *w.settings == Settings() && !w.stage.find("Idle timeout: 60m"));
}
TEST("a click on the text of a row changes the switch one time") {
    TestWindow w({ { Tab::labs, labs() } });
    const Rect at = w.stage.find("Copy only")->rect;
    w.stage.click({ 300, at.center().y });
    CHECK(w.settings->copy_only);
    w.stage.click(at.center());
    CHECK(!w.settings->copy_only);
}
TEST("the fields of the Labs page") {
    TestWindow w({ { Tab::labs, labs() } }, { .size = { 880, 1600 } }, [](TestWindow & t) { (void) t.settings.update([](Settings & s) { s.signature_enabled = s.clipboard_phrase_enabled = true; }); });
    w.stage.press("Signature text");
    w.stage.type("  Best,\n\tAlex \x01 ");
    CHECK_EQ(w.settings->signature_text, "Best, Alex");
    w.stage.type(std::string(199, 'a') + "é");
    CHECK_EQ(w.settings->signature_text.size(), 199u);
    w.stage.key(key::enter);
    CHECK(!w.stage.ui().editing());

    w.stage.press("Trigger phrase");
    w.stage.type("Insert Clip");
    CHECK_EQ(w.settings->clipboard_phrase_text, "insert clip");
    w.stage.type("oneword");
    CHECK_EQ(w.settings->clipboard_phrase_text, "insert clip");
    w.stage.key(key::escape);
    CHECK(!w.stage.ui().editing() && !w.closed && w.stage.find("Trigger phrase")->value == "insert clip");
    w.stage.press("Trigger phrase");
    w.stage.type(" ");
    CHECK_EQ(w.settings->clipboard_phrase_text, "paste clipboard");
}
TEST("pictures of the Labs page") {
    for (const auto & [name, dark, blood] : { std::tuple("labs", true, false), { "labs-light", false, false } }) TestWindow({ { Tab::labs, labs() } }, { dark, blood }, demo).picture(name);
    TestWindow w({ { Tab::labs, labs() } }, {}, demo);
    w.stage.key(key::end);
    w.stage.advance(3);
    w.picture("labs-bottom");
}

}  // namespace cex
