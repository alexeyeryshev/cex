// The text of Live Words: one line in a pill of glass. New words come in at the right, and the line moves to the left.
//
// Words that show never change, so the line is quiet: it has no punctuation, and it ignores late corrections of the model.
#pragma once
#include "curves.hpp"
#include "sketch.hpp"

namespace cex::hud {

class Words {
  public:
    static constexpr float kHeight = 38, kPadding = 18;  // Of the pill. Without words it is a circle.

    void set(std::string_view text);  // The text of the recording up to now.
    void fold(float width);           // The pill closes from this width to a circle, and the words fade.
    void clear() { *this = {}; }
    void step(float dt);
    [[nodiscard]] bool  empty() const { return words_.empty(); }
    [[nodiscard]] bool  shows() const { return !empty() && !fold_from_; }
    [[nodiscard]] float width(float limit) const;  // Of the pill.
    // `lane` is the free part of the pill. `wing` says how far the buttons are open, 0 to 1.
    void draw(Sketch & s, Rect lane, float alpha, float wing = 0) const;

  private:
    struct Word {
        std::string text;
        float       width = 0, x = 0;         // Its place in the line.
        float       wait = 0, enter = 0;      // Seconds until it comes, and then its way from the right edge, 0 to 1.
        Glide       fresh{ .value = 1 };      // A new word is brighter.
    };
    std::string       text_;
    std::vector<Word> words_;
    Glide             line_, fold_;  // The length of the line on its way to the length of all words, and the width of the pill that closes.
    float             fold_from_ = 0;
};

// The text of a preview: a sentence comes word by word, stays, and leaves. It starts again after 8.4 s.
std::string_view demo_words(float seconds);

}  // namespace cex::hud
