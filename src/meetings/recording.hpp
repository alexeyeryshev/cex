// Writes the folder of a meeting while the sound arrives.
//
//     auto recording = MeetingRecording::create(library.root, new_meeting({ .app = "Zoom" }));
//     recording->add(MeetingTrack::system, pcm);                                  // Again and again, for both tracks.
//     while (const auto part = recording->next()) recording->done(transcribe(part->pcm), settings);
//     recording->end(now_ms());                                                   // No more sound. Do the last parts.
//     const Meeting & m = recording->publish(library, true);
//
// The sound can also come from files: `recording->read(MeetingTrack::system, std::move(file))`. Then `next` reads a minute
// when it needs more sound, and the recording ends with the last file.
//
// The files on disk are correct after each call, so a crash loses only the sound that did not arrive here. `resume` makes
// the transcript of such a meeting later. The memory does not grow with the sound: a part that waits for the speech model is
// a position in the file. One thread at a time can use a recording.
#pragma once
#include "../asr/engine.hpp"
#include "chunker.hpp"
#include "echo.hpp"
#include "library.hpp"
#include "track.hpp"
#include "voices.hpp"

#include <deque>

namespace cex {

struct MeetingStart {
    std::string title;                       // Empty: "Zoom call — 3:04 PM".
    TitleSource source = TitleSource::user;  // Of the title.
    std::string app;                         // "Zoom". Empty: the user started the recording without a call.
};
Meeting new_meeting(const MeetingStart & how);  // Starts now.

class MeetingRecording {
  public:
    // Makes a folder in `root`, and locks it until the destructor.
    static Result<MeetingRecording> create(const std::string & root, Meeting meeting);
    // Opens a meeting that a crash or the end of the app cut off. `next` reads its files from the start, and the recording
    // ends with them. If the app crashes two times here, the meeting gets an error and stays as it is.
    static Result<MeetingRecording> resume(Meeting meeting);

    // The next sound of a track, 16 kHz mono. The position in the file is the time in the meeting.
    void add(MeetingTrack track, std::span<const float> pcm);
    // A time without sound becomes silence in the file. `lost`: the meeting shows it as a gap, because the sound was not
    // recorded by mistake.
    void skip(MeetingTrack track, int64_t samples, bool lost);
    void read(MeetingTrack track, AudioReader file);
    void look(const CallLook & look, int64_t at_ms) { voices_.add(look, at_ms); }
    void warn(std::string problem);  // For the manifest. The recording continues.
    void end(int64_t now);

    // A part of the sound for the speech model.
    struct Part {
        MeetingTrack track = MeetingTrack::system;
        int64_t      start_ms = 0, end_ms = 0;  // Where somebody speaks.
        Pcm          pcm;
    };
    // The oldest part that waits. It stays the oldest one until `done`. After a second error, `done` skips the part.
    std::optional<Part> next();
    void                done(const Result<std::string> & text, const Settings & settings);
    void                drop_parts(const std::string & reason);  // The speech model does not work.

    // Removes the echoes, names the voices, and writes the final files. The status tells the result: complete or failed.
    const Meeting & publish(const MeetingLibrary & library, bool speaker_names);
    void            interrupt(int64_t now);  // The app quits. The sound and the lines stay.

    [[nodiscard]] const Meeting &                  meeting() const { return meeting_; }
    [[nodiscard]] const std::vector<MeetingLine> & lines() const { return lines_; }  // In the order of time.
    [[nodiscard]] bool                             ended() const { return meeting_.ended_at_ms.has_value(); }

  private:
    struct Track {
        std::optional<TrackWriter> file;    // From the first sound.
        std::optional<AudioReader> source;
        int64_t                    unread = 0;               // The samples at the end of an old file that nobody heard.
        MeetingChunker             chunker;
        std::string                last_text;                // For the overlap with the next part.
        int64_t                    zeros           = 0;      // The microphone of a closed Mac gives only zeros.
        bool                       digital_silence = false;
        bool                       failed          = false;  // The disk is full, for example. The other track continues.
    };
    struct Waiting {
        MeetingTrack         track;
        MeetingChunker::Part part;
        bool                 failed = false;  // One time already.
    };
    MeetingRecording(Meeting meeting, Fd lock) : meeting_(std::move(meeting)), lock_(std::move(lock)) {}
    static Result<Fd> lock(const std::string & folder);
    Track & of(MeetingTrack t) { return tracks_[std::to_underlying(t)]; }
    void    hear(MeetingTrack track, std::span<const float> pcm);
    bool    change_file(MeetingTrack track, const Fn<Result<>(TrackWriter &)> & change);
    void    queue(MeetingTrack track, std::vector<MeetingChunker::Part> parts);
    bool    read_files();
    void    skip_part(const std::string & reason);
    void    settle();
    void    save() { (void) save_manifest(meeting_); }  // Without space on the disk, the recording continues as long as it can.

    Meeting                  meeting_;
    Fd                       lock_, rolling_;
    std::array<Track, 2>     tracks_;
    std::deque<Waiting>      waiting_;
    std::vector<MeetingLine> lines_;
    MeetingLevels            levels_;
    MeetingVoices            voices_;
    bool                     resumed_ = false;
    size_t                   skipped_ = 0;
    std::string              reason_;  // Why parts were skipped, or why there is no sound.
};

}  // namespace cex
