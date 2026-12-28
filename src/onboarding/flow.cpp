#include "flow.hpp"

namespace cex::guide {
namespace {

constexpr float  kSetupHolds = 1.6f, kLandedHolds = 0.9f;              // Before the demo, and after the end of the download.
constexpr double kPaceWindow = 8, kStalls = 30;                        // Seconds of a download.
constexpr double kStaleAfterReturn = 2, kStaleBeside = 6;              // Accessibility is still off after the user came back, or never left.
constexpr float  kSketchLeadIn = 0.6f, kSketchHolds = 1.6f;

}  // namespace

std::optional<Page> opens_at(const Progress & p, bool first_launch) {
    if (p.done) return {};
    if (p.step) return p.step;
    return first_launch ? std::optional(Page::setup) : std::nullopt;
}

Play::Play() {
    static constexpr float kHeard[]{ 0.16f, 0.34f, 0.54f, 0.80f, 1.04f, 1.24f, 1.42f };  // When the app hears each word.
    typing       = scene.lead_in();
    voice        = typing + scene.end + 0.8f;
    take         = voice + 1.5f;
    float landed = take + kHeld;
    for (size_t at = 0; at < kReply.size();) {
        const size_t end  = std::min(kReply.find(' ', at), kReply.size()), i = words.size();
        const float  left = width(kReply.substr(0, at), type::field), right = left + width(kReply.substr(at, end - at), type::field);
        // The pill, and the first line of the message field, on the stage of the demo.
        words.push_back({ kReply.substr(at, end - at), right, Flight({ 250, 416 }, { 40 + (left + right) / 2, 307 + type::field.line / 2 }, take + kHeard[i], 0.2f, type::field.font.size, i) });
        landed = std::max(landed, words.back().flight.lands());
        at     = end + 1;
    }
    send = landed + 0.7f;
    ends = send + 7.05f;
}

// --- The pages --------------------------------------------------------------------------------------------------

void Flow::open(Page at, bool again) {
    // The model in use, else an offer that is on this Mac, else another model on this Mac, else the recommended offer.
    const auto here = [](const Choice & c) { return !c.path.empty(); };
    auto       best = std::ranges::find_if(world.choices, [&](const Choice & c) { return here(c) && c.path == world.in_use; });
    if (best == world.choices.end()) best = std::ranges::find_if(world.choices, here);
    chosen_    = best == world.choices.end() ? (world.choices.empty() ? "" : world.choices.front().key()) : best->key();
    had_model_ = installed();
    active_    = true;
    // The first time, the user chooses if this Mac has only other models than the recommended one.
    const bool offer = at == Page::setup && !again && had_model_ && !here(world.choices.front());
    if (offer) chosen_ = world.choices.front().key(), had_model_ = false;
    picked_    = !offer;
    page_      = Page::ready == at ? Page::setup : Page::ready;  // `turn` opens a page only if it is another one.
    if (offer) {
        turn(Page::models);
    } else {
        turn(at <= Page::models ? (had_model_ ? Page::demo : Page::setup) : at == Page::demo || at == Page::ready ? at : needs());
    }
    last_      = page_;
    practised_ = page_ == Page::practice || page_ == Page::ready;
}

void Flow::turn(Page to) {
    if (page_ == to) return;
    last_        = page_;
    last_opened_ = opened_;
    page_        = to;
    opened_      = clock_;
    fresh_       = true;
    granted_at_  = kNever;
    if (to == Page::demo) play.emplace();
    if (to == Page::practice) {
        practice.emplace(seed, progress.best);
        practised_ = true;
        if (seed) ++seed;  // Other messages the next time.
    }
    save();
}
void Flow::save() {
    if (progress.step && name_of(*progress.step) == name_of(page_) && !progress.done) return;
    progress.step = page_, progress.done = false;
    ask_.save(progress);
}

Page Flow::needs() const {
    if (world.microphone != Access::granted) return Page::microphone;
    if (world.accessibility != Access::granted) return Page::accessibility;
    return model_here() ? Page::practice : Page::waiting;
}

void Flow::step(double real) {
    // Time does not go back, and a pause is not a part of the animations.
    real            = std::max(real, seen_);
    const double dt = std::min(real - std::exchange(seen_, real), 0.05);
    if (!active_) return;
    if (!std::exchange(fresh_, false)) clock_ += static_cast<float>(dt);
    follow_download(real);
    follow_accessibility(real);

    const Download * const d = world.download ? &*world.download : nullptr;
    if (picked_ && !installed() && !chosen().id.empty() && (!d || (d->phase == Download::Phase::failed && d->id != chosen_))) ask_.download(chosen_);
    if (picked_ && installed() && (world.in_use != chosen().path || world.engine == World::Engine::failed) && staged_ != chosen().path) {
        staged_ = chosen().path;
        ask_.use_model(staged_);
    }
    here_at_ = model_here() ? std::min(here_at_, clock_) : kNever;
    if (practice) {
        practice->tidy(now());
        if (practice->best() > progress.best) progress.best = practice->best(), ask_.save(progress);
    }
    advance();
}

// Goes to the next page when the page is done.
void Flow::advance() {
    const bool landed = model_here() && model_since() >= kLandedHolds;
    // True after the card of a permission flew away.
    const auto flew_off = [this](bool given) {
        granted_at_ = given ? std::min(granted_at_, clock_) : kNever;
        return since_grant() >= kGrantRests + kFloatsOff;
    };
    switch (page_) {
        case Page::setup:
            if (now() >= kSetupHolds) turn(Page::demo);
            break;
        case Page::demo:
            if (now() >= play->ends) turn(needs());
            break;
        case Page::microphone:
            if (flew_off(world.microphone == Access::granted)) turn(needs());
            break;
        case Page::accessibility:
            if (flew_off(granted())) turn(practised_ ? Page::ready : needs());
            break;
        case Page::waiting:
            if (landed) turn(needs());
            break;
        case Page::sketch: {
            // A scene ends after the user read it. When the model is here, it ends at its next pause.
            const float t = sketch_time(), before = std::exchange(sketch_seen_, t);
            if (t >= sketch->end + kSketchHolds || model_failed() || (model_here() && (t < 0 || sketch->pauses_between(before, t)))) turn(landed ? needs() : Page::waiting);
            break;
        }
        case Page::practice:
            if (!model_here()) turn(Page::waiting);
            break;
        case Page::models:
        case Page::ready: break;
    }
}

bool Flow::moves() const {
    const bool lands = page_ == Page::waiting && model_here();
    const bool plays = (page_ == Page::demo && now() < play->ends) || page_ == Page::sketch || (page_ == Page::practice && practice->moves(now()));
    const bool loads = (page_ == Page::setup || page_ == Page::waiting) && downloading();
    return now() < 1.8f || lands || plays || loads || since_grant() >= 0 || since_login() < kLoginBurst;
}

// --- The buttons ------------------------------------------------------------------------------------------------

void Flow::next() {
    switch (page_) {
        case Page::models:
            listed_ = picked_ = true;
            had_model_        = installed();
            return turn(Page::demo);
        case Page::demo: return turn(needs());
        case Page::practice: return turn(granted() ? Page::ready : needs());
        case Page::ready: return leave(false);
        default: return;
    }
}
void Flow::skip() {
    if (page_ != Page::demo && page_ != Page::practice) return;
    const Page to = needs();
    turn(to == Page::practice ? Page::ready : to);
}
void Flow::back() {
    if (listed_) turn(Page::models);
}
void Flow::pick(const Choice & c) {
    chosen_ = c.key();
    staged_.clear();
    pace_.clear();
    picked_  = true;
    stalled_ = false;
    if (world.download && world.download->phase != Download::Phase::failed && world.download->id != chosen_) ask_.stop_download();
}
void Flow::use_file(const std::string & path) {
    file_ = { .name = path.substr(path.rfind('/') + 1), .path = path };
    const auto known = std::ranges::find(world.choices, path, &Choice::path);
    pick(known == world.choices.end() ? file_ : *known);
}
void Flow::retry() {
    staged_.clear();
    if (!installed()) ask_.download(chosen_);
}
void Flow::watch_another() {
    if (page_ != Page::waiting || model_here() || !more_sketches()) return;
    sketch.emplace(waiting_script(sketches_++), kSketchLeadIn + 1);
    sketch_from_ = clock_ + kSketchLeadIn;
    sketch_seen_ = -kSketchLeadIn;
    turn(Page::sketch);
}
void Flow::allow(Permission p) {
    if (p == Permission::accessibility) ask_accessibility();
    ask_.allow(p);
}
void Flow::allow_again() {
    ask_accessibility();
    ask_.allow_again();
}
void Flow::toggle_login() {
    login_at_ = clock_;
    ask_.toggle_login();
}
void Flow::use_tap() {
    practice->short_presses = 0;
    ask_.use_tap();
}
void Flow::finish_practice() {
    if (!practice->finish(now())) next();
}
void Flow::leave(bool settings) {
    active_       = false;
    progress.step = {};
    progress.done = true;
    ask_.save(progress);
    ask_.leave(settings);
}

// --- The model and the permissions ------------------------------------------------------------------------------

const Choice & Flow::chosen() const {
    const auto c = std::ranges::find(world.choices, chosen_, &Choice::key);
    return c == world.choices.end() ? file_ : *c;
}
const Download * Flow::downloading() const {
    return world.download && world.download->id == chosen_ && world.download->phase != Download::Phase::failed ? &*world.download : nullptr;
}
bool Flow::model_failed() const {
    return installed() ? world.engine == World::Engine::failed : world.download && world.download->id == chosen_ && world.download->phase == Download::Phase::failed;
}
void Flow::follow_download(double now) {
    const Download * const d = downloading();
    if (!d) return pace_.clear(), void(stalled_ = false);
    if (pace_.empty() || pace_.back().second != d->done) pace_.emplace_back(now, d->done);
    if (pace_.size() > 2 && now - pace_.front().first > kPaceWindow) pace_.erase(pace_.begin());
    stalled_ = now - pace_.back().first >= kStalls;
}
float Flow::seconds_left() const {
    const Download * const d = downloading();
    if (!d || pace_.size() < 2) return 0;
    const double seconds = pace_.back().first - pace_.front().first, bytes = static_cast<double>(pace_.back().second) - static_cast<double>(pace_.front().second);
    return seconds < 3 || bytes <= 0 ? 0 : static_cast<float>(static_cast<double>(d->total - std::min(d->done, d->total)) * seconds / bytes);
}
void Flow::ask_accessibility() {
    asked_ = true;
    stale_ = left_ = false;
    asked_at_ = back_at_ = 0;
}
void Flow::follow_accessibility(double now) {
    if (!asked_ || stale_ || world.accessibility == Access::granted) return;
    if (asked_at_ == 0) asked_at_ = now;
    if (!world.in_front) {
        left_    = true;
        back_at_ = 0;
        return;
    }
    if (back_at_ == 0) back_at_ = now;
    stale_ = left_ ? now - back_at_ >= kStaleAfterReturn : now - asked_at_ >= kStaleBeside;
}

}  // namespace cex::guide
