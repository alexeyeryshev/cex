// The Meetings page: the recordings with their transcripts, the start of a recording, and the settings for calls.
//
//     window.add(Tab::meetings, [&] { return std::make_unique<MeetingsPane>(settings, meetings, calls, MeetingsActions{ ... }); });
//     auto opened = calls.opened.connect([&](const std::string & id) { window.open(Tab::meetings, id); });
//     window.refresh();   // After a change of the permissions.
//
// A window with enough room shows the list and the transcript side by side. A narrow window shows one of them.
#pragma once
#include "../calls/calls.hpp"
#include "../system/permissions.hpp"
#include "../window/pane.hpp"
#include "transcript_view.hpp"

namespace cex {

// What the page needs from other modules.
struct MeetingsActions {
    std::function<bool(Permission)>          granted = [](Permission) { return true; };
    std::function<void(Permission)>          allow   = [](Permission) {};       // Asks the user, or opens the System Settings.
    std::function<std::shared_ptr<void>()>   watch   = [] { return nullptr; };  // Looks for a new permission until the result ends.
    std::function<void(const std::string &)> reveal  = reveal_file;             // In the Finder.
    std::function<int64_t()>                 now_ms  = cex::now_ms;
};

class MeetingsPane final : public Pane {
  public:
    MeetingsPane(SettingsStore & settings, Meetings & meetings, Calls & calls, MeetingsActions actions);
    void                                draw(ui::Ui & ui, ui::Rect page) override;
    void                                shown() override;
    void                                hidden() override;
    [[nodiscard]] std::vector<Findable> find(std::string_view query) const override;
    void                                reveal(std::string_view id) override { wanted_ = id; }

  private:
    enum class View : uint8_t { recordings, settings };
    enum class Copy : uint8_t { document, prompt };

    [[nodiscard]] const Meeting * selected() const;
    [[nodiscard]] const Meeting & newest(const Meeting & m) const;
    [[nodiscard]] size_t          count() const { return hits_ ? hits_->size() : meetings_.list().size(); }  // Of the rows.
    [[nodiscard]] size_t          row() const;
    [[nodiscard]] bool            needs_setup() const;
    [[nodiscard]] bool            needs_sound() const;
    [[nodiscard]] bool            copied(const std::string & id, Copy what) const { return copied_ == std::pair(id, what); }

    void                      update();
    void                      open(View view);
    void                      select(size_t row);
    void                      look_for(std::string query);
    Task<>                    search(std::string query);
    Task<>                    read(std::string folder);
    template <class F> Task<> change(F edit);
    void                      save_title();
    template <class T> void   report(const Result<T> & r) { error_ = r ? "" : r.error().message; }
    void                      copy(const Meeting & m, Copy what);
    void                      show_file(const Meeting & m) const;

    void              header(ui::Ui & ui, ui::Rect page, ui::Rect column);
    void              record_button(ui::Ui & ui, ui::Rect r);
    void              note(ui::Ui & ui, ui::Rect r, std::string_view text, ui::Color color);
    void              setup(ui::Ui & ui, ui::Rect page);
    void              settings(ui::Ui & ui, ui::Rect page);
    void              permission(ui::Ui & ui, ui::Rect r, Permission p);
    void              policy(ui::Card & card);
    void              call_rule(ui::Card & card, const CallRule & rule);
    void              silence(ui::Ui & ui, ui::Rect & body);
    void              empty(ui::Ui & ui, ui::Rect r);
    void              offer(ui::Ui & ui, ui::Rect r);
    void              list(ui::Ui & ui, ui::Rect r);
    void              rows(ui::Ui & ui, ui::Rect r);
    void              meeting_row(ui::Ui & ui, ui::Rect r, const Meeting & m, size_t i, bool on);
    void              hit_row(ui::Ui & ui, ui::Rect r, const MeetingHit & hit, size_t i, bool on);
    ui::ScrollState * reader(ui::Ui & ui, ui::Rect r);
    ui::ScrollState * narrow_reader(ui::Ui & ui, ui::Rect page, ui::Rect column);
    void              facts(ui::Ui & ui, ui::Rect r);
    ui::Rect          icons(ui::Ui & ui, ui::Rect bar);
    void              question(ui::Ui & ui, ui::Rect r);
    float             document(ui::Ui & ui, ui::Rect area, ui::Rect view);
    void              rename(ui::Ui & ui, ui::Rect r);
    void              keys(ui::Ui & ui);

    SettingsStore & settings_;
    Meetings &      meetings_;
    Calls &         calls_;
    MeetingsActions actions_;

    View        view_   = View::recordings;
    bool        split_  = true;   // The list and the reader are side by side.
    bool        pushed_ = false;  // A narrow window shows the reader.
    bool        listed_ = false;  // The page knows the recordings.
    std::string error_;           // Of the last action.

    // The list.
    std::string                            selected_;           // The id. If it does not exist, the page shows the newest meeting.
    mutable std::string                    wanted_;             // The app or the quick find wants to show this meeting.
    mutable std::vector<Meeting>           searched_;           // The list for the quick find.
    std::string                            query_;
    std::optional<std::vector<MeetingHit>> hits_;               // The list shows them.
    size_t                                 hit_       = 0;
    bool                                   take_keys_ = false;  // The search field, or the field for the title, gets the keyboard.
    bool                                   to_row_    = false;  // The list scrolls to the selected row.

    // The reader.
    std::optional<Meeting>                      shown_;
    TranscriptView                              transcript_;
    bool                                        loaded_  = false;
    bool                                        confirm_ = false;  // The question before the Trash.
    std::optional<std::string>                  title_;            // The user changes it.
    uint64_t                                    visit_ = 0, reads_ = 0;
    std::optional<std::pair<std::string, Copy>> copied_;           // The id, for a moment.
    Timer                                       copied_end_;

    std::shared_ptr<void>       watch_;
    std::array<Subscription, 3> connections_;
    Alive                       alive_;
};

}  // namespace cex
