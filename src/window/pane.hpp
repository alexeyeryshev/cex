// The pages of the main window. Each feature brings its own page.
#pragma once
#include "../ui/page.hpp"

namespace cex {

enum class Tab : uint8_t { general, appearance, vocabulary, history, meetings, captures, modes, labs };
template <> inline constexpr auto kNames<Tab> = names<Tab>({
    { Tab::general, "general" },   { Tab::appearance, "appearance" }, { Tab::vocabulary, "vocabulary" }, { Tab::history, "history" },
    { Tab::meetings, "meetings" }, { Tab::captures, "captures" },     { Tab::modes, "modes" },           { Tab::labs, "labs" },
});

// The sidebar and the quick find show the pages in this order.
struct TabInfo {
    Tab              tab;
    std::string_view title, symbol, keywords;
};
inline constexpr TabInfo kTabs[] = {
    { Tab::general, "General", "gearshape", "settings preferences" },
    { Tab::appearance, "Appearance", "circle.lefthalf.filled", "theme dark light waveform icon" },
    { Tab::vocabulary, "Vocabulary", "book.closed", "words dictionary spelling replacements" },
    { Tab::history, "History", "clock.arrow.circlepath", "transcripts dictations" },
    { Tab::meetings, "Meetings", "person.2.wave.2", "calls huddles" },
    { Tab::captures, "Captures", "camera.viewfinder", "screenshots" },
    { Tab::modes, "Modes", "slider.horizontal.3", "" },
    { Tab::labs, "Labs", "flask", "experimental" },
};

// A row that the quick find (⌘K) shows.
struct Findable {
    std::string title, detail, symbol;    // Without a detail: the title of the page, or "Action".
    std::string keywords;                 // More words that find it.
    std::function<void()> run = {};       // An action. Empty: opens the page and shows the row with this title.
    bool open_page = false;               // Opens the page before `run`, for example for one transcript.
};

class Pane : public NoCopy {
  public:
    // The window makes a page when the user opens it or the quick find, so a constructor must be cheap. Read files and
    // start work in `shown()`.
    virtual ~Pane() = default;
    // Draws into `page`, the rounded area at the right of the sidebar. The window draws its background and its edge.
    // Use `page_header` and `page_body` for the usual look.
    virtual void draw(ui::Ui & ui, ui::Rect page) = 0;
    virtual void shown() {}   // The user opened this page.
    virtual void hidden() {}  // The page or the window closed. Free what only the page needs.
    virtual void refresh() {}  // The state of the app changed. A page that keeps a part of it, reads it again.
    [[nodiscard]] virtual std::vector<Findable> findable() const { return {}; }
    // Data for the quick find, such as transcripts: a few matches, the best ones first. An empty query gets the newest.
    // The window calls this also for a page that the user did not open.
    [[nodiscard]] virtual std::vector<Findable> find(std::string_view query) const { return (void) query, std::vector<Findable>{}; }
    // The user looks for a row. The window scrolls to a `Card` row with this title on its own, so only a page with other
    // rows, or with a closed part, needs this.
    virtual void reveal(std::string_view title) { (void) title; }

    // Draws the page again after a change of the state. After an event of the window this happens on its own.
    std::function<void()> redraw = [] {};
};

}  // namespace cex
