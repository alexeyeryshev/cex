// The History page: a list of the dictations with a search, and the selected one with its changes, its recording, and
// its numbers.
//
//   window.add(Tab::history, [&] { return std::make_unique<HistoryPane>(history, settings, files, player, HistoryActions{ ... }); });
//   window.refresh();   // After a new correction.
//
// The page keeps one number for each dictation. The texts of the visible rows come from the file of the history, so 10,000
// dictations need 80 KB. A change of the setting `history_retention` does not remove anything here: the app does this.
#pragma once
#include "../audio/player.hpp"
#include "../base/async.hpp"
#include "../drop/transcriber.hpp"
#include "../store/history.hpp"
#include "../system/apps.hpp"
#include "../text/vocabulary.hpp"
#include "../window/pane.hpp"
#include "diff.hpp"

#include <array>
#include <map>

namespace cex {

FilePanel audio_panel();  // Selects the files to transcribe, for this page and for the menu.

// What the page needs from other modules.
struct HistoryActions {
    // Transcribes the recording of a dictation again and writes the new text into the history. `done` gets the time of the
    // speech model. It can run after the page closed.
    std::function<void(int64_t id, std::function<void(Result<uint32_t> ms)> done)> transcribe = [](int64_t, const auto & done) { done(fail("no speech model")); };
    // The user corrected a word after a paste. The page offers a rule for it until the user answers.
    std::function<std::optional<Correction>()> correction        = [] { return std::nullopt; };
    std::function<void()>                      forget_correction = [] {};
    std::function<bool()>                      can_import        = [] { return false; };  // This Mac has data of Hex 3 or Hex 4.
    std::function<void(std::function<void(const std::string & note)> done)> import_hex   = [](const auto &) {};
    std::function<std::vector<std::string>(const FilePanel &)>              choose_files = cex::choose_files;
    std::function<Result<>(Player &, const std::string & path)>             play         = [](Player & p, const std::string & path) { return p.play(path); };
};

class HistoryPane final : public Pane {
  public:
    HistoryPane(HistoryStore & store, SettingsStore & settings, FileTranscriber & files, Player & player, HistoryActions actions);
    ~HistoryPane() override;
    void                                draw(ui::Ui & ui, ui::Rect page) override;
    void                                shown() override;
    void                                hidden() override;
    void                                refresh() override { can_import_ = actions_.can_import(); }
    [[nodiscard]] std::vector<Findable> find(std::string_view query) const override;

  private:
    enum class Mode : uint8_t { text, raw, diff };

    // The state.
    void                load();
    void                search();
    void                select(size_t row);
    void                choose(size_t row);  // The user selects a row.
    void                set_mode(ui::Ui & ui, Mode mode);
    [[nodiscard]] std::string status() const;
    const std::string & app(std::string_view bundle_id);
    void                say(std::string note);

    // The actions of a dictation.
    [[nodiscard]] std::string_view text(const Entry & e) const;
    void                           copy(ui::Ui & ui, const Entry & e);
    void                           play(const Entry & e);
    void                           stop();
    void                           transcribe(const Entry & e);
    void                           undo(const Entry & e);
    void                           remove(const Entry & e);
    void                           clear();

    // The look. In a window with enough room, `split` is true and the list and the dictation are side by side.
    void  header(ui::Ui & ui, ui::Rect r, bool split);
    void  field(ui::Ui & ui, ui::Rect r, std::string_view placeholder);
    void  modes(ui::Ui & ui, ui::Rect r);
    void  list(ui::Ui & ui, ui::Rect r, bool split);
    void  row(ui::Ui & ui, size_t i, ui::Rect r, bool split);
    void  buttons(ui::Ui & ui, const Entry & e, ui::Rect last, float step);
    void  details(ui::Ui & ui, ui::Rect r, const Entry & e);
    float document(ui::Ui & ui, ui::Rect r, const Entry & e);
    void  suggestion(ui::Ui & ui, ui::Rect r, const Correction & c);
    void  empty(ui::Ui & ui, ui::Rect r);
    void  bar(ui::Ui & ui, ui::Rect r);
    void  keys(ui::Ui & ui);

    HistoryStore &    store_;
    SettingsStore &   settings_;
    FileTranscriber & files_;
    Player &          player_;
    HistoryActions    actions_;

    History                        history_;
    std::vector<uint64_t>          rows_;          // The places of the matches in `history_`, newest first.
    size_t                         selected_ = 0;  // The row.
    int64_t                        id_       = 0;  // Of the selected dictation. It stays selected when the rows change.
    mutable std::optional<int64_t> wanted_;        // The quick find wants to show this one.
    Mode                           mode_ = Mode::text;
    std::string                    query_, note_;
    std::string                    unreadable_;  // The name of an old file of the history.
    uint64_t                       queries_    = 0;      // A new query starts at the top of the list.
    bool                           stale_      = true;   // The file has changes.
    bool                           searching_  = false;  // The search field has the keyboard, or gets it now.
    bool                           typed_      = false;  // It got the keyboard because the user typed.
    bool                           to_row_     = false;  // The list scrolls to the selected row.
    bool                           confirm_    = false;  // The user pressed Clear.
    bool                           busy_       = false;  // A dictation becomes text again.
    bool                           can_import_ = false;
    int64_t                        copied_ = 0, playing_ = 0;  // The ids.
    Timer                          copied_end_;

    // The selected dictation, ready to draw. The lines of a long text take some milliseconds.
    struct Document {
        float                        width = 0;
        ui::Color                    ink;
        ui::TextBlock                text;
        std::optional<ui::TextBlock> raw;
        std::vector<DiffWord>        words;
    };
    std::optional<Document>                         document_;
    std::map<std::string, std::string, std::less<>> apps_;  // The names. macOS needs some time for each.

    std::array<Subscription, 4> connections_;
    Alive                       alive_;
};

}  // namespace cex
