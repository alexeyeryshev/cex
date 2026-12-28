// The rules of the practice. Messages come in, and the user answers the lit one with the voice. The last word of the answer calls down lightning
// that burns the message. The third message is a certificate that the user signs with a name. After its score, more messages come.
//
// Everything has a time on the clock of the page, so the view can draw each moment.
#pragma once
#include "effects.hpp"

namespace cex::guide {

inline constexpr Size  kPracticeStage{ 880, 620 };
inline constexpr Point kPracticePill{ 440, 586 };
inline constexpr float kLetterWidth = 404, kCertificateHeight = 150, kSignY = 96;

struct Letter {
    std::string_view from, place, body;  // `place` is a channel or a group.
    float            heat;               // How hard the answer hits, 0 to 1.
    [[nodiscard]] bool slack() const { return place.starts_with('#'); }
};

// One message, and the answer on its way to it.
struct Round {
    struct Word {
        size_t from, size;  // In the text.
        float  x;           // The middle of the word in its line.
        int    line;
        Flight flight;
    };
    int               n;
    const Letter *    letter;  // The certificate has none.
    float             heat;
    Point             home, from;  // Where the card rests, and how far away it starts.
    float             arrive, lit = kNever, strike = kNever;
    std::string       text;
    std::vector<Word> words;
    bool              answered = false;

    [[nodiscard]] const Type & font() const { return letter ? type::field : type::sign; }
    [[nodiscard]] std::vector<std::string_view> body() const;
    [[nodiscard]] int   lines() const { return words.empty() ? 1 : words.back().line + 1; }
    [[nodiscard]] float reply_y() const;
    [[nodiscard]] Size  size() const { return { kLetterWidth, letter ? reply_y() + 28 + type::field.line * static_cast<float>(lines()) : kCertificateHeight }; }
    [[nodiscard]] Point words_at() const { return letter ? Point{ 26, reply_y() + 7 } : Point{ 16, kSignY }; }
    [[nodiscard]] Point place(const Word & w) const;  // The middle of a word on the card.
    [[nodiscard]] std::string_view word(size_t i) const { return std::string_view(text).substr(words[i].from, words[i].size); }
    static constexpr float kStops = 0.07f;
    [[nodiscard]] float burst() const { return strike + kStops; }  // The card starts to burn after a short stop.
    // Puts the words of `said` into the reply as far as they fit. New words start to fly, `gap` seconds after each other.
    void answer(std::string_view said, float now, float gap);
};

struct Score {
    float at;          // When the card comes up, and from where.
    Point from;
    int   burnt, best;  // `best` is the best score before.
};

// What the app tells about a dictation while the practice is open.
enum class Hearing : uint8_t { started, partial, transcribing, heard, discarded, cancelled, failed };

class Practice {
  public:
    enum class Phase : uint8_t { waiting, listening, transcribing, too_short, nothing_heard, heard, failed };

    // `seed` shuffles the messages. 0 keeps their order.
    explicit Practice(uint64_t seed = 0, int best = 0);

    void observe(Hearing what, std::string_view text, float now);
    void type_in(std::string_view text, float now);  // An answer from the keyboard.
    void rub_out(float now);
    void send(float now) { observe(Hearing::heard, std::string(typed_), now); }
    bool finish(float now);  // Brings the score up. False if nobody answered a message.
    void keep_playing(float now);
    void tidy(float now);    // Drops burnt messages, and words that nobody finished.
    void scroll(float by, float room) { scrolled_ = std::clamp(scrolled_ + by, 0.f, room); }

    [[nodiscard]] bool  playing() const { return !score_ || kept_ < kNever; }  // Not while the score is up.
    [[nodiscard]] bool  scored(float now) const { return !playing() && now >= score_->at; }
    [[nodiscard]] float clear(const Round & r, float now) const { return r.letter || !score_ ? 1 : 1 - smooth((now - score_->at) / 0.14f); }  // The certificate makes way for its score.
    [[nodiscard]] bool  moves(float now) const;
    [[nodiscard]] float beckons(float now) const;  // 1 while the practice asks for an answer. It rests when nobody plays.
    [[nodiscard]] int   burnt(float now) const;
    [[nodiscard]] bool  works(float now) const { return !holding_ && let_go_ <= now && now - let_go_ < 6; }  // The text of the dictation is on its way.
    [[nodiscard]] bool  holding() const { return holding_; }
    [[nodiscard]] bool  typing() const { return !typed_.empty(); }
    [[nodiscard]] float turned() const { return turned_; }  // When the user pressed or released the shortcut.
    [[nodiscard]] float kept() const { return kept_; }
    [[nodiscard]] Phase phase() const { return phase_; }
    [[nodiscard]] int   best() const { return best_; }
    [[nodiscard]] float seconds() const { return std::max((score_ ? score_->at : 0) - began_, 0.f); }
    [[nodiscard]] int   words() const { return words_; }
    [[nodiscard]] int   keys() const { return keys_; }
    [[nodiscard]] float scrolled() const { return scrolled_; }
    [[nodiscard]] const std::vector<Round> &   rounds() const { return rounds_; }
    [[nodiscard]] const std::optional<Score> & score() const { return score_; }
    [[nodiscard]] std::string_view             signature() const;
    struct Answer {
        const Letter * letter;
        std::string    text;
    };
    [[nodiscard]] const std::vector<Answer> & answers() const { return answers_; }
    // The message to answer.
    [[nodiscard]] auto * next(this auto && self) {
        const auto i = std::ranges::find(self.rounds_, false, &Round::answered);
        return i == self.rounds_.end() ? nullptr : &*i;
    }

    int short_presses = 0;  // After two of them, the view offers "Use tap to start".

  private:
    void    deal(float at);
    void    stir(float now);
    void    settle(Score score);
    void    hold(float now);
    void    release(float now);
    void    hear(std::string_view text, float now);
    void    paste(std::string_view text, float now);
    void    forget(float now);
    Round * answering(float now);  // The message that gets an answer from now on.
    [[nodiscard]] ptrdiff_t waiting() const { return std::ranges::count(rounds_, false, &Round::answered); }

    uint64_t             seed_;
    int                  best_;
    std::vector<Round>   rounds_;
    int                  dealt_ = 0, swept_ = 0;  // All messages so far, and the burnt ones that are gone.
    Phase                phase_ = Phase::waiting;
    bool                 holding_ = false;
    float                turned_ = -100, let_go_ = kNever, began_ = kNever, hushed_ = kNever, kept_ = kNever, stirred_ = 0, woke_ = -100;
    std::string          typed_, partial_;
    std::optional<Score> score_;
    std::vector<Answer>  answers_;
    float                scrolled_ = 0;
    int                  words_ = 0, keys_ = 0;
};

}  // namespace cex::guide
