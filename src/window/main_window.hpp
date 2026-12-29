// The main window: a sidebar, one page for each feature, the quick find (⌘K), and the sheet with all shortcuts (⌘/).
//
//   MainWindow window(settings, shortcut_editor, { .version = app_version() });
//   window.add(Tab::history, [&] { return std::make_unique<HistoryPane>(history, settings, actions); });
//   window.open(Tab::history);
//
// A page exists from the time when the user opens it until the window closes. The closed window keeps only these functions.
#pragma once
#include "../ui/window.hpp"
#include "find.hpp"
#include "holy_light.hpp"
#include "shortcuts.hpp"

namespace cex {

// What the window needs from other modules. The quick find does not show an action without a function.
struct MainActions {
    std::string                                   version;     // Of the app.
    std::function<void(std::vector<std::string>)> transcribe;  // Files that the user dropped on the window.
    std::function<void(std::string_view)>         open_url;
    std::function<void()>                         capture_area, capture_window, record_screen, copy_text, annotate, open_paste_picker, import_hex;
    std::function<bool()>                         can_import;  // This Mac has data of Hex 3 or Hex 4.
};
using MakePane = Fn<std::unique_ptr<Pane>()>;
using Pages    = std::array<MakePane, std::size(kTabs)>;

// The content of the window. A test can draw it on a `ui::Stage`.
class MainView : NoCopy {
  public:
    MainView(SettingsStore & settings, ShortcutEditor & shortcuts, const MainActions & actions, const Pages & pages);
    ~MainView();
    void draw(ui::Ui & ui);
    void open(ui::Ui & ui, Tab tab, std::string_view row = {});
    void refresh();              // The state of the app changed.
    void say(std::string note);  // Shows it at the lower edge of the page for 4 seconds.
    [[nodiscard]] Tab tab() const { return tab_; }

    Fn<void()> redraw = [] {}, close = [] {};
    bool       still  = false;  // The user wants reduced motion.

  private:
    struct Page {
        std::unique_ptr<Pane> pane;
        bool                  opened = false;  // The quick find needs all pages for a moment.
    };
    SettingsStore &     settings_;
    ShortcutEditor &    shortcuts_;
    const MainActions & actions_;
    const Pages &       make_;

    std::array<Page, std::size(kTabs)> pages_;
    Tab                                tab_     = Tab::general;
    uint64_t                           visit_   = 0;
    std::optional<FindSheet>           find_;
    std::optional<std::string>         filter_;  // The sheet with the shortcuts is open.
    bool                               dropping_ = false;
    std::string                        note_;
    double                             note_end_ = 0;  // 0: the next frame starts the time.
    ui::Image                          icon_;
    HolyLight                          light_;
    std::optional<AppIcon>             icon_of_;

    Page & page(Tab tab);
    bool   command(ui::Ui & ui, const ui::Event & e);
    void   sidebar(ui::Ui & ui);
    void   footer(ui::Ui & ui);
    void   drop_area(ui::Ui & ui);
    void   show_note(ui::Ui & ui, ui::Rect page);
    void   open_find(ui::Ui & ui);
    void   close_find();
    void   show_shortcuts(ui::Ui & ui, bool show);
    std::vector<Findable> window_actions();
};

class MainWindow : NoCopy {
  public:
    MainWindow(SettingsStore & settings, ShortcutEditor & shortcuts, MainActions actions);
    ~MainWindow();
    void add(Tab tab, MakePane make) { pages_[static_cast<size_t>(tab)] = std::move(make); }

    // Without a tab, an open window keeps its page, and a new window shows General. `row` is the title of a row there.
    void open(std::optional<Tab> tab = {}, std::string_view row = {});
    void close();
    void refresh();  // The state of the app changed, so the open page shows the new one.
    void say(std::string note);  // A short answer, such as "Copied capture to clipboard". A closed window ignores it.
    [[nodiscard]] std::optional<Tab> tab() const;  // Empty: the window is closed.
    // The content for a stage, without a window.
    [[nodiscard]] std::unique_ptr<MainView> view() { return std::make_unique<MainView>(settings_, shortcuts_, actions_, pages_); }

    Signal<> opening;  // The window shows next. The app needs its Dock icon now.
    Signal<> closed;

  private:
    struct Open;
    SettingsStore &       settings_;
    ShortcutEditor &      shortcuts_;
    MainActions           actions_;
    Pages                 pages_;
    std::unique_ptr<Open> open_;
    Alive                 alive_;
};

}  // namespace cex
