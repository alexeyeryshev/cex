// The turns of a meeting: who speaks, when, and the words.
//
//     TranscriptView transcript;
//     transcript.set(meeting_turns(meeting, lines));
//     auto & scroll = ui.scroll_area(view, [&](ui::Rect area) { return transcript.draw(ui, area, view, true); });
//     transcript.hold(scroll);
//
// A meeting of three hours has some thousand turns. Only the turns near the view have a layout. The others guess their
// height from the number of letters, and `hold` keeps the text on the screen in its place when they get the real one.
#pragma once
#include "../meetings/format.hpp"
#include "../ui/ui.hpp"

namespace cex {

class TranscriptView {
  public:
    void               set(std::vector<MeetingTurn> turns);
    [[nodiscard]] bool empty() const { return rows_.empty(); }
    [[nodiscard]] bool has(MeetingTrack t) const { return std::ranges::any_of(rows_, [t](const Row & r) { return r.turn.track == t; }); }
    [[nodiscard]] bool editing() const { return edit_.at >= 0; }  // The user writes the name of a speaker.
    // Draws the turns from the top of `area`, and returns their height. The user can change them only if `editable`.
    float draw(ui::Ui & ui, ui::Rect area, ui::Rect view, bool editable);
    void  hold(ui::ScrollState & scroll);

    Fn<void(const MeetingTurn &)>                           remove;  // The user wants this.
    Fn<void(const MeetingTurn &, const std::string & name)> name;    // The new name of the speaker.

  private:
    struct Row {
        MeetingTurn                  turn;
        std::optional<ui::TextBlock> text;            // Near the view.
        float                        text_height = 0;
        bool                         hot         = false;  // The pointer is on it.
        [[nodiscard]] float          height() const;
    };
    void draw(ui::Ui & ui, Row & row, ui::Rect r, bool editable);

    std::vector<Row> rows_;
    float            width_ = 0, shift_ = 0;
    ui::Color        ink_;
    struct {
        int64_t     at = -1;  // The start of the turn whose speaker gets a name.
        std::string name;
    } edit_;
};

}  // namespace cex
