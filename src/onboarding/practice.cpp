#include "practice.hpp"

#include "../base/text.hpp"

#include <numeric>

namespace cex::guide {
namespace {

constexpr int   kOpening = 3, kCertificate = 2;  // Two messages and the certificate come before the score.
constexpr float kFirstArrives = 0.3f, kLights = 1, kAfterLanding = 0.12f, kBeckons = 45;

// Nine stories of three messages.
constexpr Letter kLetters[]{
    { "Sam next door", "", "are you near the store? could you grab some milk", 0.5f },
    { "Sam next door", "", "also eggs. and a ladder. don't ask", 0.65f },
    { "Sam next door", "", "fine. the goose is on the roof again", 0.92f },
    { "Priya", "#general", "can we sync for 5 mins before standup?", 0.5f },
    { "Priya", "#general", "update: the 5 min sync is now a two-day offsite", 0.65f },
    { "Priya", "#general", "the offsite is in a canoe. bring your laptop", 0.9f },
    { "Mom", "Family chat", "who has the tupperware with the blue lid", 0.6f },
    { "Mom", "Family chat", "your father says it's an heirloom now", 0.7f },
    { "Mom", "Family chat", "christmas is cancelled until the lid comes home", 0.92f },
    { "Dave · Landlord", "", "stopping by tuesday to check the smoke alarm", 0.5f },
    { "Dave · Landlord", "", "bringing my cousin. he's sort of a plumber", 0.8f },
    { "Dave · Landlord", "", "good news, my cousin lives in your boiler now", 0.9f },
    { "Jordan · Hinge", "", "hey! still on for coffee saturday?", 0.5f },
    { "Jordan · Hinge", "", "my mom's coming too. she wants to vet you", 0.65f },
    { "Jordan · Hinge", "", "mom booked a venue. we get engaged at two", 0.92f },
    { "Tom", "#group-4", "did anyone start the slides?", 0.55f },
    { "Tom", "#group-4", "ok I started. it's one slide. it says hi", 0.7f },
    { "Tom", "#group-4", "we present in 10. I'm at the airport. good luck", 0.92f },
    { "Riley · Pet sitter", "", "fed the cat! she seems a bit judgmental", 0.6f },
    { "Riley · Pet sitter", "", "she found the thermostat. it's 90 degrees", 0.7f },
    { "Riley · Pet sitter", "", "she changed the wifi password and won't tell me", 0.95f },
    { "Dad", "", "how do I make the text bigger", 0.5f },
    { "Dad", "", "the text is huge now. one word per screen", 0.65f },
    { "Dad", "", "I pressed something and the fridge is on zoom", 0.92f },
    { "Dax", "#opencode", "can you look at the effect PR before 5", 0.6f },
    { "Adam", "#hex", "hex just typed my standup into figma", 0.75f },
    { "Frank", "#hex", "the PR is reviewing us now. changes requested", 0.92f },
};
constexpr size_t kStories = std::size(kLetters) / 3;

struct Home {
    Point at, from;
};
constexpr Home kFirstHomes[]{ { { 30, 128 }, { -520, 40 } }, { { 446, 218 }, { 520, -30 } }, { { 30, 318 }, { -80, 420 } } };
constexpr Home kLaterHomes[]{ { { 446, 140 }, { 500, -60 } }, { { 30, 260 }, { -520, 0 } }, { { 446, 330 }, { 480, 300 } }, { { 30, 128 }, { -520, -30 } } };

// The stories come in a new order each time through them.
size_t story_at(uint64_t seed, size_t n) {
    std::array<size_t, kStories> order;
    std::iota(order.begin(), order.end(), 0uz);
    uint64_t state = seed ^ n / kStories * 0x9E3779B97F4A7C15u;
    for (size_t i = kStories - 1; seed && i > 0; --i) {
        uint64_t z = state += 0x9E3779B97F4A7C15u;
        z          = (z ^ z >> 30) * 0xBF58476D1CE4E5B9u;
        z          = (z ^ z >> 27) * 0x94D049BB133111EBu;
        std::swap(order[i], order[(z ^ z >> 31) % (i + 1)]);
    }
    return order[n % kStories];
}

}  // namespace

// --- One message ------------------------------------------------------------------------------------------------

std::vector<std::string_view> Round::body() const { return letter ? wrap(letter->body, type::ui, 334) : std::vector<std::string_view>{}; }
float Round::reply_y() const { return letter ? 58 + type::ui.line * static_cast<float>(body().size()) : kSignY; }
Point Round::place(const Word & w) const { return words_at() + Point{ w.x, (static_cast<float>(w.line) + 0.5f) * font().line }; }

void Round::answer(std::string_view said, float now, float gap) {
    const std::string  all    = join(split_words(said), " ");
    const float        limit  = letter ? 294 : 372;
    const int          room   = letter ? 3 : 1;
    std::vector<Word>  before = std::exchange(words, {});
    int                line   = 0;
    for (size_t at = 0, row = 0; at < all.size();) {
        const size_t           end  = std::min(all.find(' ', at), all.size());
        const std::string_view word = std::string_view(all).substr(at, end - at);
        if (at > row && width(std::string_view(all).substr(row, end - row), font()) > limit) row = at, ++line;
        if (line >= room) break;
        const size_t i     = words.size();
        const float  start = i < before.size() ? before[i].flight.start : i == 0 ? now : std::max(words.back().flight.start + gap, now);
        const float  x     = width(std::string_view(all).substr(row, at - row), font()) + width(word, font()) / 2;
        const Point  to    = home + words_at() + Point{ x, (static_cast<float>(line) + 0.5f) * font().line };
        words.push_back({ at, word.size(), x, line, Flight(kPracticePill, to, start, heat, font().font.size, i) });
        at = end + 1;
    }
    text = words.empty() ? std::string() : all.substr(0, words.back().from + words.back().size);
}

// --- The practice -----------------------------------------------------------------------------------------------

Practice::Practice(uint64_t seed, int best) : seed_(seed), best_(best) {
    deal(kFirstArrives);
    rounds_.front().lit = kFirstArrives + kLights;
}

void Practice::deal(float at) {
    if (dealt_ >= kOpening && kept_ >= kNever) return;
    const int    n    = dealt_++;
    const size_t ix   = static_cast<size_t>(n < kCertificate ? n : n - 1);
    const Home   home = n < kOpening ? kFirstHomes[n] : kLaterHomes[static_cast<size_t>(n - kOpening) % std::size(kLaterHomes)];
    const Letter * const letter = n == kCertificate ? nullptr : &kLetters[story_at(seed_, ix / 3) * 3 + ix % 3];
    rounds_.push_back({ .n = n, .letter = letter, .heat = letter ? letter->heat : 0.62f, .home = home.at, .from = home.from, .arrive = at });
}
void Practice::stir(float now) {
    if (now - stirred_ >= kBeckons - 5) woke_ = now;
    stirred_ = now;
}
Round * Practice::answering(float now) {
    if (!playing()) return nullptr;
    began_          = std::min(began_, now);
    Round * const r = next();
    if (r) r->lit = std::min(r->lit, now);
    return r;
}

void Practice::observe(Hearing what, std::string_view text, float now) {
    text = trim(text);
    switch (what) {
        case Hearing::started:
            phase_ = Phase::listening;
            partial_.clear();
            return hold(now);
        case Hearing::partial:
            if (text.empty() || phase_ == Phase::heard || (phase_ == Phase::listening && partial_ == text)) return;
            phase_   = Phase::listening;
            partial_ = text;
            return hear(text, now);
        case Hearing::transcribing:
            if (phase_ == Phase::transcribing || phase_ == Phase::heard) return;
            phase_ = Phase::transcribing;
            return release(now);
        case Hearing::heard:
            phase_ = text.empty() ? Phase::nothing_heard : Phase::heard;
            return text.empty() ? forget(now) : paste(text, now);
        case Hearing::discarded:
            if (phase_ == Phase::heard) return;
            if (phase_ != Phase::transcribing) ++short_presses;
            phase_ = phase_ == Phase::transcribing ? Phase::nothing_heard : Phase::too_short;
            return forget(now);
        case Hearing::cancelled:
            if (phase_ == Phase::heard || phase_ == Phase::waiting) return;
            phase_ = Phase::waiting;
            return forget(now);
        case Hearing::failed: phase_ = Phase::failed; return forget(now);
    }
}

void Practice::hold(float now) {
    stir(now);
    let_go_ = kNever;
    if (holding_) return;
    if (answering(now) && waiting() == 1) deal(now);
    holding_ = true;
    turned_  = now;
}
void Practice::release(float now) {
    stir(now);
    if (!std::exchange(holding_, false)) return;
    turned_ = let_go_ = now;
}
void Practice::hear(std::string_view text, float now) {
    stir(now);
    hushed_ = kNever;
    if (Round * const r = answering(now)) r->answer(text, now, 0.04f);
}
void Practice::paste(std::string_view text, float now) {
    release(now);
    let_go_ = hushed_ = kNever;
    typed_.clear();
    Round * const r = answering(now);
    if (!r) return;
    r->answer(text, now, 0.06f);
    if (r->words.empty()) return;
    float landed = now;
    for (const Round::Word & w : r->words) landed = std::max(landed, w.flight.lands());
    r->answered       = true;
    r->strike         = landed + kAfterLanding;
    const float burst = r->burst();
    words_ += static_cast<int>(r->words.size());
    if (r->letter) answers_.push_back({ r->letter, r->text });
    if (r->n == kCertificate) return settle({ .at = burst + 0.85f, .from = r->home + Point{ kLetterWidth / 2, kCertificateHeight / 2 }, .burnt = 0, .best = 0 });
    if (waiting() == 0) deal(now);
    if (Round * const after = next(); after && after->lit >= kNever) after->lit = std::max(after->arrive + 1.1f, burst + 0.6f);
}
void Practice::forget(float now) {
    release(now);
    let_go_ = hushed_ = kNever;
    typed_.clear();
    for (Round & r : rounds_)
        if (!r.answered) r.text.clear(), r.words.clear();
}

// The score counts all messages that burn before it comes up.
void Practice::settle(Score score) {
    score.burnt = burnt(score.at);
    score.best  = best_;
    best_       = std::max(best_, score.burnt);
    score_      = score;
    kept_       = kNever;
    scrolled_   = 0;
}
bool Practice::finish(float now) {
    if (!playing()) return true;
    if (swept_ == 0 && std::ranges::none_of(rounds_, &Round::answered)) return false;
    float at = now;
    for (const Round & r : rounds_)
        if (r.answered) at = std::max(at, r.burst() + 0.35f);
    forget(now);
    settle({ .at = at, .from = { kPracticeStage.w / 2, kPracticePill.y }, .burnt = 0, .best = 0 });
    return true;
}
void Practice::keep_playing(float now) {
    if (playing()) return;
    kept_ = stirred_ = woke_ = now;
    if (waiting() == 0) deal(now);
    next()->lit = now + kLights;
}

void Practice::type_in(std::string_view text, float now) {
    if (!playing() || holding_) return;
    typed_ += text;
    ++keys_;
    if (!trim(typed_).empty()) hear(typed_, now);
}
void Practice::rub_out(float now) {
    if (typed_.empty()) return;
    while (typed_.size() > 1 && (typed_.back() & 0xC0) == 0x80) typed_.pop_back();
    typed_.pop_back();
    const std::string left = typed_;
    trim(left).empty() ? forget(now) : hear(left, now);
    typed_ = left;
}
void Practice::tidy(float now) {
    if (const Round * const r = next(); r && !holding_ && typed_.empty() && !r->words.empty()) {
        hushed_ = std::min(hushed_, now);
        if (now - hushed_ > 8) forget(now);
    }
    // The first three stay, because one of them has the signature.
    while (rounds_.size() > kOpening && now >= rounds_[kOpening].burst() + 3) rounds_.erase(rounds_.begin() + kOpening), ++swept_;
}

float Practice::beckons(float now) const { return smooth((now - woke_) / 0.6f) * (1 - smooth((now - stirred_ - kBeckons + 5) / 5)); }
bool  Practice::moves(float now) const { return playing() ? now < stirred_ + kBeckons + 0.1f : now < score_->at + 2.6f; }
int   Practice::burnt(float now) const {
    return swept_ + static_cast<int>(std::ranges::count_if(rounds_, [now](const Round & r) { return now >= r.burst(); }));
}
std::string_view Practice::signature() const {
    const auto r = std::ranges::find(rounds_, kCertificate, &Round::n);
    return r != rounds_.end() && r->answered ? std::string_view(r->text) : std::string_view();
}

}  // namespace cex::guide
