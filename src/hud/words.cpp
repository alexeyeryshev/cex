#include "words.hpp"

#include "../base/text.hpp"

namespace cex::hud {
namespace {

constexpr ui::Font kFont{ .size = 15, .weight = ui::Weight::medium };
constexpr float    kEnter = 0.22f, kNext = 0.022f, kLastWait = 0.096f;  // Seconds. Several new words come one after the other.
constexpr float    kEnterFrom = Words::kPadding + 12;                   // Points behind the end of the line.

// A model often adds a comma and removes it again.
std::string_view without_marks(std::string_view word) {
    constexpr std::string_view kMarks = ",.?!;:";
    const size_t               from = word.find_first_not_of(kMarks);
    return from == word.npos ? std::string_view() : word.substr(from, word.find_last_not_of(kMarks) + 1 - from);
}

}  // namespace

void Words::set(std::string_view text) {
    if (text == text_) return;
    if (fold_from_) clear();
    text_ = text;
    std::vector<std::string_view> now;
    for (const auto word : split_words(text))
        if (const auto w = without_marks(word); !w.empty()) now.push_back(w);
    if (now.size() < words_.size()) return now.empty() ? clear() : void();

    const size_t old = words_.size();
    // The model writes the last word in parts: "some", and then "something".
    if (old && now[old - 1].size() > words_.back().text.size() && starts_ascii(now[old - 1], words_.back().text)) {
        Word & last = words_.back();
        last.text = now[old - 1], last.width = ui::text_width(last.text, kFont), last.fresh = { .value = 1 };
    }
    const float space = ui::text_width("a b", kFont) - ui::text_width("ab", kFont);
    for (const auto word : std::span(now).subspan(old)) {
        const float wait = std::min(float(words_.size() - old) * kNext, kLastWait), x = words_.empty() ? 0 : words_.back().x + words_.back().width + space;
        words_.push_back({ .text = std::string(word), .width = ui::text_width(word, kFont), .x = x, .wait = wait });
    }
}

void Words::fold(float width) {
    if (words_.empty() || width <= kHeight) return clear();
    fold_from_ = width, fold_ = { .value = width };
    text_.clear();
}

void Words::step(float dt) {
    if (words_.empty()) return;
    if (fold_from_) return fold_.step(kHeight, 8, dt) && fold_.value > kHeight + 0.25f ? void() : clear();
    line_.step(words_.back().x + words_.back().width, 17.5f, dt);
    for (Word & w : words_) {
        if (w.wait > 0) w.wait -= dt;
        else w.enter = std::min(w.enter + dt / kEnter, 1.f);
        w.fresh.step(0, 2.8f, dt);
    }
}

float Words::width(float limit) const {
    const float all = fold_from_ ? fold_.value : words_.empty() ? 0 : line_.value + 2 * kPadding;
    return std::clamp(all, kHeight, std::max(limit, kHeight));
}

void Words::draw(Sketch & s, Rect lane, float alpha, float wing) const {
    constexpr Ink kCalm = fade(kLabel, 0.62f);
    if (const float open = (fold_.value - kHeight) / (fold_from_ - kHeight); fold_from_) alpha *= open * open;
    if (alpha <= 0.01f) return;
    // The end of the line has a fixed place, so the words do not jump when the pill grows.
    const float start = lane.right() - kPadding - line_.value;
    Lens        lens{ .pill = lane, .left = start < lane.x + kPadding - 0.36f ? 1.f : 0.f, .wing = wing };
    for (const Word & w : words_) {
        const float left = 1 - w.enter, x = start + w.x + kEnterFrom * left * left * left * left;
        if (x + w.width < lane.x - 4 || x > lane.right() + 4) continue;
        lens.right = clamp01((x + w.width - lane.right()) / kPadding + 1);
        s.word(Rect{ x, lane.y + 5, w.width, 28 }.inset(-2, 0), w.text, kFont, fade(mix(kCalm, kPearlCore, std::max(w.fresh.value, left)), alpha), lens);
    }
}

std::string_view demo_words(float seconds) {
    constexpr std::string_view kText = "Let's ship the beta right after lunch and share a quick note with the team.";
    const float                t     = wrap(seconds, 8.4f);
    if (t < 1 || t >= 7.2f) return {};
    size_t end = 0;
    for (int words = int((t - 1) / 0.28f) + 1; words > 0 && end != kText.npos; --words) end = kText.find(' ', end + 1);
    return kText.substr(0, end);
}

}  // namespace cex::hud
