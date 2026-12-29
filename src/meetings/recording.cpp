#include "recording.hpp"

#include "../base/clock.hpp"
#include "../text/pipeline.hpp"

#include <algorithm>
#include <fcntl.h>
#include <ranges>
#include <sys/file.h>
#include <unistd.h>

namespace cex {
namespace {

constexpr size_t  kFileStep       = 60 * kSampleRate;
constexpr int64_t kDigitalSilence = 5 * kSampleRate;
constexpr size_t  kTries          = 2;  // To finish an old meeting.

constexpr int64_t to_ms(int64_t samples) { return samples * 1000 / kSampleRate; }

// After a cut without a pause, the last part and this part share two seconds of sound. Removes the words that both have.
std::string without_overlap(std::string_view last, std::string_view text) {
    const auto before = split_words(last), words = split_words(text);
    const auto same   = [](std::string_view a, std::string_view b) {
        const auto x = spoken_words(a), y = spoken_words(b);
        return !x.empty() && !y.empty() && x[0] == y[0];
    };
    for (size_t n = std::min({ before.size(), words.size(), size_t{ 12 } }); n > 0; --n)
        if ((n > 1 || words[0].size() >= 5) && std::ranges::equal(before | std::views::drop(before.size() - n), words | std::views::take(n), same)) return join(words | std::views::drop(n), " ");
    return std::string(text);
}

std::string skip_note(size_t parts, std::string_view reason) {
    return std::format("{} meeting segment{} could not be transcribed ({}). Audio is saved in the meeting folder.", parts, parts == 1 ? "" : "s", reason);
}

}  // namespace

Meeting new_meeting(const MeetingStart & how) {
    const int64_t now    = now_ms();
    const auto    offset = local_utc_offset(now);
    Meeting       m{ .id = std::to_string(now), .title = std::string(trim(how.title)), .status = MeetingStatus::recording, .created_at_ms = now, .created_tz_offset_secs = offset };
    m.app          = how.app;
    m.title_source = how.source;
    if (m.title.empty()) {
        m.title        = standard_title(how.app, now, offset);
        m.title_source = how.app.empty() ? TitleSource::standard : TitleSource::call;
    }
    return m;
}

Result<MeetingRecording> MeetingRecording::create(const std::string & root, Meeting m) {
    m.folder      = root + '/' + m.id;
    m.in_progress = true;
    if (file_exists(m.folder)) return fail("Meeting already exists");
    if (!make_folders(m.folder)) return fail("Could not create the meeting folder");
    auto locked = lock(m.folder);
    if (!locked) return std::unexpected(locked.error());
    if (const auto ok = save_manifest(m); !ok) return std::unexpected(ok.error());
    return MeetingRecording(std::move(m), std::move(*locked));
}
// The library tests this lock with a short lock of its own. So if the folder is not free, it can be free a moment later.
Result<Fd> MeetingRecording::lock(const std::string & folder) {
    Fd file(::open((folder + "/.writer").c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0600));
    for (int i = 0; file && i < 20; ++i, ::usleep(1000))
        if (::flock(file.fd, LOCK_EX | LOCK_NB) == 0) return file;
    return fail("Could not lock the meeting folder");
}

Result<MeetingRecording> MeetingRecording::resume(Meeting m) {
    auto locked = lock(m.folder);
    if (!locked) return std::unexpected(locked.error());
    MeetingRecording r(std::move(m), std::move(*locked));
    r.resumed_ = true;

    // Each try leaves a mark until its orderly end.
    const std::string tries = r.meeting_.folder + "/.recovery", before = read_file(tries, 16).value_or("");
    if (before.size() >= kTries) {
        r.meeting_.status = MeetingStatus::interrupted;
        r.meeting_.error  = "recovery did not finish";
        r.save(), r.settle();
        return fail("{}", r.meeting_.error);
    }
    if (const auto ok = write_file(tries, before + '.'); !ok) return std::unexpected(ok.error());

    r.meeting_.status      = MeetingStatus::transcribing;
    r.meeting_.in_progress = true;
    r.meeting_.ended_at_ms.reset();
    bool sound = false;
    for (const auto t : kMeetingTracks) {
        auto file = TrackWriter::open(r.meeting_.folder + '/' + file_name(r.meeting_.track(t).file));
        if (!file || !file->samples()) continue;
        r.of(t).unread = file->samples();
        r.of(t).file.emplace(std::move(*file));
        sound = true;
    }
    r.save();
    if (!sound) r.end(now_ms());
    return r;
}
// The next start of the app can try again.
void MeetingRecording::settle() {
    if (resumed_) remove_file(meeting_.folder + "/.recovery");
}

void MeetingRecording::warn(std::string problem) {
    meeting_.warning = std::move(problem);
    save();
}

// The first sound makes the file. False: this track does not work any more.
bool MeetingRecording::change_file(MeetingTrack t, const Fn<Result<>(TrackWriter &)> & change) {
    auto &       track = of(t);
    const auto & name  = meeting_.track(t).file;
    if (track.failed) return false;
    if (!track.file)
        if (auto file = TrackWriter::create(meeting_.folder + '/' + name)) track.file.emplace(std::move(*file));
    if (track.file && change(*track.file)) return true;
    track.failed = true;
    warn(std::format("Could not save {}", name));
    return false;
}

void MeetingRecording::queue(MeetingTrack t, std::vector<MeetingChunker::Part> parts) {
    for (const auto & part : parts) waiting_.push_back({ t, part });
}

void MeetingRecording::add(MeetingTrack t, std::span<const float> pcm) {
    if (!pcm.empty() && change_file(t, [&](TrackWriter & file) { return file.add(pcm); })) hear(t, pcm);
}
void MeetingRecording::hear(MeetingTrack t, std::span<const float> pcm) {
    auto & track = of(t);
    for (const float v : pcm) {
        track.zeros = v == 0 ? track.zeros + 1 : 0;
        track.digital_silence |= track.zeros >= kDigitalSilence;
    }
    levels_.add(t, pcm);
    queue(t, track.chunker.add(pcm));
}

void MeetingRecording::skip(MeetingTrack t, int64_t samples, bool lost) {
    if (samples <= 0 || !change_file(t, [&](TrackWriter & file) { return file.skip(samples); })) return;
    auto &        track = of(t);
    const int64_t end   = track.file->samples();
    levels_.skip(t, samples);
    queue(t, track.chunker.finish());
    track.chunker = MeetingChunker(end);
    if (!lost || end == samples) return;
    meeting_.track(t).gaps.push_back({ to_ms(end - samples), to_ms(samples) });
    save();
}

void MeetingRecording::read(MeetingTrack t, AudioReader file) {
    of(t).source    = std::move(file);
    meeting_.status = MeetingStatus::transcribing;
    save();
}

// False: there is no more sound to read.
bool MeetingRecording::read_files() {
    const auto has_sound = [](const Track & t) { return t.source || t.unread; };
    bool       reading   = false;
    for (const auto t : kMeetingTracks) {
        auto & track = of(t);
        if (!has_sound(track)) continue;
        reading = true;
        if (track.unread) {
            const int64_t begin = track.file->samples() - track.unread, size = std::min(track.unread, int64_t{ kFileStep });
            const auto    pcm = track.file->read(begin, begin + size);
            if (pcm) hear(t, *pcm);
            else warn(pcm.error().message);
            track.unread = pcm ? track.unread - size : 0;
            continue;
        }
        const auto pcm = track.source->read(kFileStep);
        if (pcm) add(t, *pcm);
        else warn(pcm.error().message);
        if (!pcm || pcm->empty() || track.failed) track.source.reset();
    }
    if (reading && std::ranges::none_of(tracks_, has_sound)) end(now_ms());
    return reading;
}

void MeetingRecording::end(int64_t now) {
    const bool live = meeting_.status == MeetingStatus::recording || resumed_;
    for (const auto t : kMeetingTracks) {
        auto & track = of(t);
        queue(t, track.chunker.finish());
        if (track.file) meeting_.track(t).samples = track.file->samples();
    }
    const int64_t system = meeting_.system.samples, microphone = meeting_.microphone.samples;
    if (resumed_) now = meeting_.created_at_ms + to_ms(std::max(system, microphone));  // The files tell when the sound stopped.
    // In an old file, a pause and a mute are zeros too. So only a track without any sound counts there.
    const auto & mic = of(MeetingTrack::microphone);
    if (system && microphone && (resumed_ ? mic.zeros == microphone : mic.digital_silence)) meeting_.microphone.warning = "digital_silence";
    if (!system && !microphone) reason_ = live ? "No meeting audio was captured" : "no meeting audio was captured";
    else if (live && !microphone) meeting_.warning = "Microphone audio was unavailable";
    else if (live && !system) meeting_.warning = "System audio was unavailable";
    meeting_.status      = MeetingStatus::transcribing;
    meeting_.ended_at_ms = now;
    meeting_.duration_ms = live ? std::max<int64_t>(0, now - meeting_.created_at_ms) : to_ms(std::max(system, microphone));
    save();
}

std::optional<MeetingRecording::Part> MeetingRecording::next() {
    while (!waiting_.empty() || read_files()) {
        if (waiting_.empty()) continue;
        const auto & [track, part, _] = waiting_.front();
        auto pcm                      = of(track).file->read(part.begin, part.end);
        if (pcm) return Part{ track, to_ms(part.speech_begin), to_ms(part.speech_end), std::make_shared<const std::vector<float>>(std::move(*pcm)) };
        skip_part(pcm.error().message);
    }
    return {};
}

void MeetingRecording::done(const Result<std::string> & text, const Settings & settings) {
    auto & [t, part, failed] = waiting_.front();
    if (!text) {
        if (std::exchange(failed, true)) skip_part(text.error().message);
        return;
    }
    auto &      last  = of(t).last_text;
    const auto  raw   = trim(*text);
    const auto  clean = plain_transcript(part.overlaps ? without_overlap(last, raw) : raw, settings);
    MeetingLine line{ .track = t, .start_ms = to_ms(part.speech_begin), .end_ms = to_ms(part.speech_end), .text = std::string(trim(clean)) };
    if (!raw.empty()) last = raw;
    waiting_.pop_front();
    if (line.text.empty()) return;

    if (!resumed_) {  // An old meeting has the draft from before. It stays until the transcript is complete.
        const std::string path = meeting_.folder + "/transcript.rolling.ndjson", row = line_row(line);
        if (!rolling_) rolling_ = Fd(::open(path.c_str(), O_WRONLY | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600));
        if (!rolling_ || !write_all(rolling_.fd, row.data(), row.size(), ::lseek(rolling_.fd, 0, SEEK_END))) warn(std::format("failed to append {}", path));
        meeting_.transcript = TranscriptKind::rolling;
    }
    lines_.insert(std::ranges::upper_bound(lines_, by_time(line), {}, by_time), std::move(line));
    if (voices_.name(meeting_, lines_)) save();
}

void MeetingRecording::skip_part(const std::string & reason) {
    waiting_.pop_front();
    reason_ = reason;
    warn(skip_note(++skipped_, reason));
}

void MeetingRecording::drop_parts(const std::string & reason) {
    while (!waiting_.empty()) skip_part(reason);
}

const Meeting & MeetingRecording::publish(const MeetingLibrary & library, bool speaker_names) {
    const std::string note = skipped_ ? skip_note(skipped_, reason_) : reason_;
    if (!note.empty()) (void) write_file(meeting_.folder + "/transcript.error", note);
    settle();
    meeting_.in_progress = false;
    if (lines_.empty() && !note.empty()) {
        meeting_.status = MeetingStatus::failed;
        meeting_.error  = note;
        save();
        return meeting_;
    }
    if (!note.empty()) meeting_.warning = note;
    if (!meeting_.imported) meeting_.echoes = remove_echoes(lines_, levels_);
    if (speaker_names) {
        voices_.name(meeting_, lines_);
    } else {
        std::erase_if(meeting_.speakers, [](const MeetingSpeaker & s) { return s.from == NameSource::call_app; });
        for (auto & line : lines_)
            if (!meeting_.speaker(line.speaker)) line.speaker.clear();
    }
    meeting_.status = MeetingStatus::complete;
    if (const auto ok = library.publish(meeting_, lines_); !ok) {
        meeting_.status = MeetingStatus::failed;
        meeting_.error  = ok.error().message;
        save();
    } else {
        remove_file(meeting_.folder + "/transcript.rolling.ndjson");
    }
    return meeting_;
}

void MeetingRecording::interrupt(int64_t now) {
    if (!ended()) end(now);
    settle();
    meeting_.status      = MeetingStatus::interrupted;
    meeting_.in_progress = false;
    save();
}

}  // namespace cex
