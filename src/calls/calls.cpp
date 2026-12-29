#include "calls.hpp"

#include "../base/paths.hpp"
#include "../system/clipboard.hpp"

namespace cex {
namespace {

// A page can get its address or its name later. Without a question for the user, there is no hurry.
constexpr auto kNoPage = 1s, kPage = 2s, kIdlePage = 10s;
constexpr auto kPatience = 15s;  // Headphones give their first sound some seconds after the start.

// Holds a subscription while it is necessary.
template <class F> void keep(std::optional<Subscription> & watch, bool wanted, F && begin) {
    if (!wanted) watch.reset();
    else if (!watch) watch = begin();
}

Result<> only_error(const Result<std::string> & r) { return r ? Result<>{} : std::unexpected(r.error()); }

}  // namespace

Calls::Calls(SettingsStore & settings, Meetings & meetings, CallHost host)
    : settings_(settings), meetings_(meetings), host_(std::move(host)), seen_(data_path("seen-calls.json")) {
    connections_ = {
        settings_.changed.connect([this](const Settings &) { update(); }),
        meetings_.changed.connect([this] { step(); }),
        meetings_.saved.connect([this](const Meeting & m) {
            if (m.imported || m.status != MeetingStatus::complete) return;
            saved_ = m;
            step();
        }),
    };
    update();
}

void Calls::update() {
    calendar_allowed_ = settings_->meetings_enabled && host_.calendar_allowed();
    step();
}

// Runs after each change, and when the timer ends.
void Calls::step() {
    const Settings & s      = *settings_;
    const bool       on     = s.meetings_enabled;
    const Time       now    = host_.now();
    const int64_t    now_ms = host_.now_ms();
    if (std::exchange(recording_, meetings_.recording()) != meetings_.recording()) {
        if (recording_) since_ = now - std::chrono::milliseconds(now_ms - meetings_.current()->created_at_ms), detector_.started(call_);
        else detector_.stopped(now), call_.reset();
    }

    keep(users_watch_, on || recording_, [this] { return host_.microphone_users([this](std::vector<Call> users) { users_ = std::move(users), step(); }); });
    keep(calendar_watch_, on && calendar_allowed_, [this] { return host_.calendar([this](std::vector<CalendarEvent> events) { events_ = std::move(events), step(); }); });
    // In a recording without a call, the user can still be in a huddle.
    const bool huddle = recording_ && s.meetings_speaker_names && (call_ ? call_->key == kSlackKey : std::ranges::contains(users_, kSlackKey, &Call::key));
    keep(huddle_watch_, huddle, [this] { return host_.huddle([this](const CallLook & look) { meetings_.look(look); }); });
    if (!users_watch_) users_.clear();
    if (!calendar_watch_) events_.clear(), dismissed_.clear();

    read_pages(now);
    const std::vector<Call> active = calls();
    switch (detector_.update(active, s, recording_, now)) {
    case CallDetector::Action::record:
        if (!meetings_.current()) (void) start(detector_.candidate());
        break;
    case CallDetector::Action::stop: (void) meetings_.stop(); break;
    case CallDetector::Action::none: break;
    }

    // A page that is not a call service gets a row in the settings only if Cex offered to record it.
    for (const Call & c : active)
        if (on && c.known) seen_.note(c, now_ms);
    if (const Call * c = detector_.offer()) seen_.note(*c, now_ms);

    const bool   idle  = on && s.meetings_reminder && !meetings_.current() && !detector_.offer();
    const auto * event = idle ? event_to_announce(events_, now_ms, dismissed_) : nullptr;
    reminder_ = event ? std::optional(*event) : std::nullopt;
    if (!on || recording_ || detector_.offer() || reminder_) saved_.reset();

    next_ = detector_.deadline();
    const auto at = [this](Time t) { next_ = next_ ? std::min(*next_, t) : t; };
    silence_ = silent_side();
    if (silence_ != Silence::none && now - since_ < kPatience) at(since_ + kPatience), silence_ = Silence::none;
    if (const int64_t t = idle ? next_announcement(events_, now_ms, dismissed_) : INT64_MAX; t != INT64_MAX) at(now + std::chrono::milliseconds(t - now_ms));
    for (const auto & [_, tab] : tabs_)
        if (!recording_ && !tab.reading) at(tab.next);
    const auto wait = next_ ? std::max<Clock::duration>(*next_ - now, 0s) : 0s;
    timer_ = next_ ? Timer::once(wait, [this] { step(); }, std::min<Clock::duration>(wait / 10, 1s)) : Timer();
    changed();
}

// Nobody speaks for a long time in many calls, but real sound always has some noise. So the sign is that no real sound came since the start.
Silence Calls::silent_side() const {
    if (!recording_) return Silence::none;
    if (!users_.empty() && !meetings_.heard(MeetingTrack::microphone)) return Silence::microphone;  // Without a call, the user perhaps wants no microphone.
    return meetings_.heard(MeetingTrack::system) || host_.sound_allowed() ? Silence::none : Silence::others;
}

void Calls::read_pages(Time now) {
    std::erase_if(tabs_, [this](const auto & tab) { return !std::ranges::contains(users_, tab.first, &Call::browser); });
    std::vector<std::string> late;
    for (const Call & user : users_) {
        if (user.browser.empty()) continue;
        Tab & tab = tabs_.try_emplace(user.browser, Tab{ .next = now }).first->second;
        if (!recording_ && now >= tab.next && !std::exchange(tab.reading, true)) late.push_back(user.browser);
    }
    for (const std::string & browser : late)
        host_.read_page(browser, [this, browser, alive = alive_.weak()](Page page) {
            if (alive.expired()) return;
            const auto it = tabs_.find(browser);
            if (it == tabs_.end()) return;
            Tab &      tab   = it->second;
            const bool found = !page.url.empty() || !page.title.empty();
            if (found) tab.page = std::move(page);
            tab.next    = host_.now() + (!detector_.deadline() ? kIdlePage : found ? kPage : kNoPage);
            tab.reading = false;
            step();
        });
}
std::vector<Call> Calls::calls() const {
    std::vector<Call> out = users_;
    for (Call & call : out)
        if (const auto tab = tabs_.find(call.browser); tab != tabs_.end()) call = call_on_page(call, tab->second.page);
    return out;
}

// --- Actions -----------------------------------------------------------------------------------------------------

Result<std::string> Calls::start(Call call) {
    MeetingStart how{ .title = call.title, .source = TitleSource::call, .app = call.label };
    if (const auto * event = event_at(events_, host_.now_ms()); event && how.title.empty()) how.title = event->title, how.source = TitleSource::calendar;
    call_ = std::move(call);
    auto id = meetings_.start(how);
    if (!id) call_.reset();
    return id;
}
Result<std::string> Calls::record() {
    const auto * event = event_at(events_, host_.now_ms());
    return meetings_.start(event ? MeetingStart{ .title = event->title, .source = TitleSource::calendar } : MeetingStart{});
}

Result<> Calls::act(Capsule::Action action) {
    const Defer     after([this] { step(); });
    const Meeting * shown = recording_ ? meetings_.current() : saved_ ? &*saved_ : nullptr;
    const auto      rule  = [this](const Call & c, MeetingPolicy p) { settings_.update([&](Settings & s) { set_policy(s, c.key, c.label, p); }); };
    // The capsule can change while the pointer comes, so an action without its content does nothing.
    const std::optional<Call> offer = detector_.offer() ? std::optional(*detector_.offer()) : std::nullopt;
    switch (action) {
    case Capsule::Action::record:
        if (offer) return only_error(start(*offer));
        if (!reminder_) break;
        dismissed_.push_back(reminder_->id);
        return only_error(meetings_.start({ .title = reminder_->title, .source = TitleSource::calendar }));
    case Capsule::Action::always:
        if (!offer || !offer->can_always_record()) break;
        rule(*offer, MeetingPolicy::always_record);
        return only_error(start(*offer));
    case Capsule::Action::never:
        if (offer) rule(*offer, MeetingPolicy::never_offer), detector_.dismiss_offer();
        break;
    case Capsule::Action::dismiss:
        if (offer) detector_.dismiss_offer();
        else if (reminder_) dismissed_.push_back(reminder_->id);
        else saved_.reset();
        break;
    case Capsule::Action::read_rules: detector_.hold_offer(true, host_.now()); break;
    case Capsule::Action::leave_rules: detector_.hold_offer(false, host_.now()); break;
    case Capsule::Action::join:
        if (const std::string link = reminder_ ? reminder_->link : ""; !link.empty()) host_.open_url(link);
        break;
    case Capsule::Action::stop: return only_error(meetings_.stop());
    case Capsule::Action::keep: detector_.keep_recording(); break;
    case Capsule::Action::pause: meetings_.pause(!meetings_.paused()); break;
    case Capsule::Action::mute: meetings_.mute(!meetings_.muted()); break;
    case Capsule::Action::copy_prompt:
        if (!shown) return fail("No meeting");
        clipboard::copy(agent_prompt(*shown));
        break;
    case Capsule::Action::copy_text:
        if (!shown) return fail("No meeting");
        copy_text(*shown);
        break;
    case Capsule::Action::open:
        if (const std::string id = shown ? shown->id : ""; !id.empty()) saved_.reset(), opened(id);
        break;
    }
    return {};
}

void Calls::copy_text(const Meeting & m) const {
    const Meeting * now  = meetings_.current();
    const auto      copy = [&](std::span<const MeetingLine> lines) { clipboard::copy(meeting_document(m, lines, settings_->meetings_speaker_names)); };
    now && now->id == m.id ? copy(meetings_.current_lines()) : copy(meetings_.library().lines(m));
}

Task<> Calls::copy_last() const {
    if (!meetings_.current_lines().empty()) copy_text(*meetings_.current());
    else {
        const auto  files = meetings_.library();
        const bool  names = settings_->meetings_speaker_names;
        std::string text;
        co_await background();
        for (const Meeting & m : files.list())
            if (const auto lines = files.lines(m); !lines.empty()) {
                text = meeting_document(m, lines, names);
                break;
            }
        co_await main_thread();
        if (!text.empty()) clipboard::copy(text);
    }
}

std::optional<Capsule::Content> Calls::capsule() const {
    const Meeting * now = meetings_.current();
    if (recording_) {
        if (const auto & end = detector_.ended()) return Capsule::Ended{ end->stop_at };
        if (!settings_->meetings_indicator) return {};
        return Capsule::Recording{ since_, now ? std::string(now->shown_title()) : "", meetings_.paused(), meetings_.muted(), text_of(silence_) };
    }
    if (now && now->status == MeetingStatus::transcribing && !now->imported) return Capsule::Saving{};
    if (const Call * c = detector_.offer()) return Capsule::Offer{ c->title.empty() ? c->headline() : c->title, c->label, c->can_always_record() };
    if (reminder_) return Capsule::Reminder{ reminder_->title, "Starts " + start_label(reminder_->start_ms, host_.now_ms()), !reminder_->link.empty() };
    if (saved_) return Capsule::Saved{ std::string(saved_->shown_title()), saved_->duration_ms.value_or(0) };
    return {};
}

}  // namespace cex
