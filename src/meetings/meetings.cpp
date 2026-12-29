#include "meetings.hpp"

#include "../base/files.hpp"

#include <algorithm>

namespace cex {
namespace {

constexpr auto    kPartLimit = 90s;   // A part of 14 seconds needs less than a second.
constexpr int64_t kJitter    = 4'000;  // Samples. The blocks arrive some milliseconds too early or too late.

constexpr int64_t samples_in(Clock::duration d) { return std::chrono::duration_cast<std::chrono::microseconds>(d).count() * kSampleRate / 1'000'000; }

void launch(Task<> t) { start(std::move(t)); }  // In a member function, `start` is the one of `Meetings`.

}  // namespace

Meetings::Meetings(SettingsStore & settings, MeetingHost host) : settings_(settings), host_(std::move(host)) {}
Meetings::~Meetings() { halt(); }

Result<> Meetings::not_busy() const { return current_ ? fail("meeting recorder is busy ({})", name_of(current_->status)) : Result<>{}; }

Result<std::string> Meetings::start(const MeetingStart & how) {
    if (const auto ok = not_busy(); !ok) return std::unexpected(ok.error());
    Meeting meeting = new_meeting(how);
    started_        = Clock::now();
    size_t sources  = 0;
    for (const auto t : kMeetingTracks) {
        of(t)       = { .written = started_, .last = started_ };
        auto source = host_.listen(t, [this, t](const AudioBlock & b) { hear(t, b); }, [this, t](const std::string & reason) { lose(t, reason); });
        if (source) of(t).source = std::move(*source), ++sources;
        else meeting.warning = t == MeetingTrack::system ? "System audio tap unavailable; recording microphone track" : source.error().message;
    }
    auto recording = sources ? MeetingRecording::create(library().root, std::move(meeting)) : fail("{}", meeting.warning);
    if (!recording) {
        inputs_ = {};
        return std::unexpected(recording.error());
    }
    return begin(std::move(*recording));
}

std::string Meetings::begin(MeetingRecording recording) {
    recording_ = std::make_shared<MeetingRecording>(std::move(recording));
    current_   = recording_->meeting();
    lines_.clear();
    const std::string id = current_->id;  // `changed` can end the meeting.
    changed();
    refresh();
    wake();
    return id;
}

Result<std::string> Meetings::stop() {
    if (!recording()) return fail("No meeting is recording");
    write();
    inputs_ = {};
    paused_ = muted_ = false;
    queue_.run([r = recording_, now = now_ms()] { r->end(now); });
    current_->status = MeetingStatus::transcribing;
    const std::string id = current_->id;
    changed();
    wake();
    return id;
}

// Ends the meeting now. The parts that wait do not become text.
void Meetings::halt() {
    write();
    inputs_ = {};
    paused_ = muted_ = working_ = false;
    stop_.request_stop();
    for (auto * const slot : { &recording_, &old_ })
        if (const auto r = std::exchange(*slot, nullptr)) queue_.run_and_wait([&] { r->interrupt(now_ms()); });
    current_.reset();
    lines_.clear();
}

// --- The sound -----------------------------------------------------------------------------------------------

bool Meetings::silenced(MeetingTrack t) const {
    return paused_ || (t == MeetingTrack::microphone && (muted_ || (listening_ && settings_->meeting_exclude_dictation)));
}

void Meetings::hear(MeetingTrack t, const AudioBlock & b) {
    auto &     input = of(t);
    const auto now   = Clock::now();
    if (now - input.last > input.wait) input.wait = now - input.last, input.wait_at = input.samples;
    input.last = now;
    input.samples += std::ssize(b.pcm);
    if (!silenced(t)) input.pcm.append_range(b.pcm);
    input.level = silenced(t) ? 0 : std::max(t == MeetingTrack::microphone ? b.peak : b.rms, input.level * 0.82f);
    if (!input.heard && std::ranges::any_of(b.pcm, [](float v) { return v != 0; })) {
        input.heard = true;
        on_main([this, alive = alive_.weak()] {
            if (!alive.expired()) changed();
        });
    }

    // After a break, many blocks arrive at once. The write comes after the last one of them.
    if ((input.samples >= kSampleRate || input.written == started_) && !std::exchange(writing_, true))
        on_main([this, alive = alive_.weak()] {
            if (alive.expired()) return;
            writing_ = false;
            write();
            wake();
        });
    level(of(MeetingTrack::microphone).level, of(MeetingTrack::system).level);
}

void Meetings::lose(MeetingTrack t, const std::string & reason) {
    if (!recording()) return;
    queue_.run([r = recording_, text = t == MeetingTrack::system ? "System audio tap unavailable; recording microphone track" : reason] { r->warn(text); });
    wake();
}

void Meetings::write() {
    for (const auto t : kMeetingTracks) {
        auto & input = of(t);
        if (!input.samples || !recording_) continue;
        // The blocks fill the time since the last write. If they do not, the sound of the longest wait is lost.
        const int64_t missing = samples_in(input.last - input.written) - input.samples, lost = missing >= (input.written == started_ ? 1 : kJitter) ? missing : 0;
        queue_.run([r = recording_, t, pcm = std::exchange(input.pcm, {}), samples = std::exchange(input.samples, 0), at = static_cast<size_t>(input.wait_at), lost] {
            const std::span<const float> all(pcm);
            if (std::ssize(all) < samples) return r->skip(t, lost + samples, false);
            r->add(t, all.first(at));
            r->skip(t, lost, true);
            r->add(t, all.subspan(at));
        });
        input.written = input.last;
        input.wait    = {};
    }
}

void Meetings::pause(bool on) {
    if (!recording() || paused_ == on) return;
    write();
    paused_ = on;
    changed();
}

void Meetings::mute(bool on) {
    if (!recording() || muted_ == on) return;
    write();
    muted_ = on;
    changed();
}

void Meetings::dictation(bool active, bool listening) {
    if (listening != listening_) write();
    listening_ = listening;
    if (std::exchange(dictating_, active) == active) return;
    if (active) stop_.request_stop();
    else wake();
}

void Meetings::look(const CallLook & look) {
    if (!recording() || !settings_->meetings_speaker_names) return;
    queue_.run([r = recording_, look, at = std::chrono::duration_cast<std::chrono::milliseconds>(look.at - started_).count()] { r->look(look, std::max<int64_t>(0, at)); });
}

// --- The words -----------------------------------------------------------------------------------------------

void Meetings::wake() {
    if (!recording_ && !old_ && unfinished_.empty()) return;
    more_ = true;
    if (!std::exchange(working_, true)) launch(work());
}

// Takes the parts to the speech model, one after the other. After the end of the sound, it publishes the meeting.
Task<> Meetings::work() {
    const auto alive = alive_.weak();
    while (std::exchange(more_, false) && !dictating_) {
        while (!recording_ && !old_ && !unfinished_.empty()) {
            auto next = MeetingRecording::resume(std::move(unfinished_.back()));
            unfinished_.pop_back();
            if (next) old_ = std::make_shared<MeetingRecording>(std::move(*next));
            refresh();
        }
        const bool live      = recording_ != nullptr;  // Until this function ends it.
        const auto recording = live ? recording_ : old_;
        if (!recording) break;
        co_await on(queue_);
        const auto part  = recording->next();
        const bool ready = !part && recording->ended();
        Meeting    now   = recording->meeting();
        co_await main_thread();
        if (alive.expired()) co_return;  // Test this after each wait and each signal.
        if (live && now != *current_ && now.status >= current_->status) {  // `stop` can be faster than this copy.
            current_ = std::move(now);
            changed();
            if (alive.expired()) co_return;
        }
        if (ready) {
            const auto files = library();
            const bool names = settings_->meetings_speaker_names;
            co_await on(queue_);
            const Meeting m = recording->publish(files, names);
            co_await main_thread();
            if (alive.expired()) co_return;
            more_ = true;  // Perhaps an old meeting waits.
            (live ? recording_ : old_).reset();
            if (live) current_.reset(), lines_.clear();
            changed();
            if (alive.expired()) co_return;
            refresh();
            if (live && m.status == MeetingStatus::complete) saved(m);
            if (alive.expired()) co_return;
            continue;
        }
        if (!part) continue;
        if (dictating_) break;

        stop_            = {};
        const auto begun = Clock::now();
        const auto limit = Timer::once(kPartLimit, [stop = stop_]() mutable { stop.request_stop(); });
        auto       text  = co_await host_.transcribe(part->pcm, stop_.get_token());
        if (alive.expired()) co_return;
        more_ = true;
        if (!text && stop_.stop_requested()) {
            if (Clock::now() - begun < kPartLimit) continue;  // A dictation goes first. The part still waits.
            text = fail("Meeting transcription timed out");
        }
        const bool     no_model = !text && text.error() == kNoSpeechModel;
        const Settings settings = *settings_;
        co_await on(queue_);
        if (no_model && !live) recording->interrupt(now_ms());  // The next start of the app tries again.
        else if (no_model) recording->drop_parts(text.error().message);
        else recording->done(text, settings);
        now        = recording->meeting();
        auto lines = live ? recording->lines() : std::vector<MeetingLine>();
        co_await main_thread();
        if (alive.expired()) co_return;
        if (no_model && !live) old_.reset(), unfinished_.clear(), refresh();
        if (!live) continue;
        if (now.status >= current_->status) current_ = std::move(now);
        lines_ = std::move(lines);
        changed();
        if (alive.expired()) co_return;
    }
    working_ = false;
}

void   Meetings::recover() { launch(find_unfinished()); }
Task<> Meetings::find_unfinished() {
    const auto alive = alive_.weak();
    const auto files = library();
    co_await background();
    const auto all = files.list();
    co_await main_thread();
    if (alive.expired()) co_return;
    unfinished_ = unfinished_meetings(all, settings_->meetings_retention, now_ms());
    wake();
}

// --- The library --------------------------------------------------------------------------------------------

void Meetings::refresh() { launch(read_list()); }

Task<> Meetings::read_list() {
    const auto alive   = alive_.weak();
    const auto files   = library();
    const auto request = ++last_list_;
    co_await background();
    auto all = files.list();
    co_await main_thread();
    if (alive.expired() || request != last_list_) co_return;
    // A Markdown file in a folder that the user selected belongs to the user, so it stays.
    for (const Meeting & old : expired_meetings(all, settings_->meetings_retention, now_ms()))
        if (files.remove(old, host_.trash, folder_of(old.export_path) == standard_exports())) std::erase_if(all, [&](const Meeting & m) { return m.folder == old.folder; });
    list_ = std::move(all);
    index_.reset();
    changed();
}

Result<> Meetings::remove(const std::string & id) {
    const auto at = std::ranges::find(list_, id, &Meeting::id);
    if (at == list_.end()) return fail("meeting '{}' not found", id);
    if (const auto ok = library().remove(*at, host_.trash); !ok) return ok;
    list_.erase(at);
    index_.reset();
    changed();
    return {};
}

Task<std::vector<MeetingHit>> Meetings::search(std::string query, size_t limit) {
    const auto alive = alive_.weak();
    const auto files = library();
    const auto list  = last_list_;
    auto       index = index_;
    co_await background();
    if (!index) {
        const auto fresh = std::make_shared<MeetingIndex>();
        for (const Meeting & m : files.list()) fresh->add(m, files.lines(m));
        index = fresh;
    }
    auto hits = index->search(query, true, limit);
    co_await main_thread();
    if (!alive.expired() && list == last_list_) index_ = index;
    co_return hits;
}

}  // namespace cex
