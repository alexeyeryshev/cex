// The meetings of the app: the one that runs now, and the list of the saved ones. Main thread only.
//
//     Meetings meetings(settings, system_meeting_host(microphone, speech, [&] { load_model(); }, [&] { return options_of(*settings); }));
//     auto change = meetings.changed.connect([&] { redraw(); });
//     if (const auto id = meetings.start({ .app = "Zoom" }); !id) show(id.error().message);
//     meetings.stop();                                    // The last parts become text, and then `saved` runs.
//
//     auto m = co_await meetings.edit([=](const MeetingLibrary & l) { return l.rename(id, title); });
//
// One meeting runs at a time: a recording, or a file that becomes a transcript. A dictation goes first on the speech model:
// call `dictation` when one starts and when it ends. Call `recover` once after the start of the app. Then the meetings that a
// crash cut off get their transcripts, but only while nothing else runs.
#pragma once
#include "../audio/microphone.hpp"
#include "../base/async.hpp"
#include "recording.hpp"
#include "search.hpp"

namespace cex {

class Speech;
struct SpeechOptions;

// The parts of the app that a meeting needs. A test gives other functions.
struct MeetingHost {
    // Starts the sound of a track. The result stops it in its destructor. `lost` tells why no sound comes.
    Fn<Result<std::shared_ptr<void>>(MeetingTrack, Fn<void(const AudioBlock &)> block, Fn<void(const std::string &)> lost)> listen;
    // The words in a part of a meeting, as the model writes them. `kNoSpeechModel` if there is no model.
    Fn<Task<Result<std::string>>(Pcm, std::stop_token)> transcribe;
    Trash                                               trash;
};
inline const Error kNoSpeechModel{ "The transcription model is unavailable" };
// `load_model` runs if the app freed the model. `options` runs for each part, so a new setting works from the next part on.
MeetingHost system_meeting_host(Microphone & microphone, Speech & speech, Fn<void()> load_model, Fn<SpeechOptions()> options);

class Meetings : NoCopy {
  public:
    Meetings(SettingsStore & settings, MeetingHost host);
    ~Meetings();  // A running meeting ends. Its sound and its lines stay in the library as "interrupted".

    // --- The meeting that runs now ---

    Result<std::string>       start(const MeetingStart & how = {});  // Returns the id.
    Result<std::string>       stop();                                // The end of the sound. Returns the id.
    void                      pause(bool on);                        // Silence in both tracks. The time continues.
    void                      mute(bool on);                         // Silence in the microphone track.

    [[nodiscard]] const Meeting *              current() const { return current_ ? &*current_ : nullptr; }  // Null: no meeting runs.
    [[nodiscard]] std::span<const MeetingLine> current_lines() const { return lines_; }                     // In the order of time.
    [[nodiscard]] bool                         recording() const { return current_ && current_->status == MeetingStatus::recording; }
    [[nodiscard]] bool                         paused() const { return paused_; }
    [[nodiscard]] bool                         muted() const { return muted_; }
    // A track gave a real sound since the start of the recording. Digital silence is none: a microphone in a quiet room has some noise.
    [[nodiscard]] bool                         heard(MeetingTrack t) const { return inputs_[std::to_underlying(t)].heard; }

    // A dictation is active from the first key to the paste. During `listening`, the microphone belongs to it, and a
    // setting keeps these words out of the meeting.
    void dictation(bool active, bool listening);
    // Who is in the call and who speaks now. See voices.hpp.
    void look(const CallLook & look);
    // Finishes the meetings that a crash or the end of the app cut off, the oldest first. The user sees only the list change.
    void recover();

    // --- The library ---

    [[nodiscard]] std::span<const Meeting> list() const { return list_; }  // Newest first. Empty before the first `refresh`.
    void                                   refresh();                      // Reads the folders, and moves old meetings to the Trash.
    [[nodiscard]] MeetingLibrary           library() const { return MeetingLibrary::standard(*settings_); }
    // Runs a function on another thread with the library, and reads the list again.
    template <class F> auto edit(F change) -> Task<std::invoke_result_t<F &, const MeetingLibrary &>> {
        const auto alive = alive_.weak();
        const auto files = library();
        co_await background();
        auto result = change(files);
        co_await main_thread();
        if (!alive.expired()) refresh();
        co_return result;
    }
    Result<>                      remove(const std::string & id);  // Moves a meeting to the Trash.
    // The first search reads all transcripts and keeps them. `end_search` frees them.
    Task<std::vector<MeetingHit>> search(std::string query, size_t limit = 40);
    void                          end_search() { index_.reset(); }

    Signal<>                changed;  // The running meeting, its lines, or the list.
    Signal<float, float>    level;    // The loudness of the user and of the others, from 0 to 1, for each block of a recording.
    Signal<const Meeting &> saved;    // A transcript is ready.

  private:
    // The sound of a track since the last write.
    struct Input {
        std::shared_ptr<void> source;
        std::vector<float>    pcm;            // Shorter than `samples` in a time of silence, such as a pause.
        int64_t               samples = 0;
        Clock::time_point     written, last;  // The arrival of the last block before the last write, and of the last block.
        Clock::duration       wait{};         // The longest time between two blocks since then,
        int64_t               wait_at = 0;    // and its position.
        float                 level   = 0;
        bool                  heard   = false;
    };
    Input &                of(MeetingTrack t) { return inputs_[std::to_underlying(t)]; }
    [[nodiscard]] bool     silenced(MeetingTrack t) const;
    void                   hear(MeetingTrack t, const AudioBlock & block);
    void                   lose(MeetingTrack t, const std::string & reason);
    void                   write();
    [[nodiscard]] Result<> not_busy() const;
    std::string            begin(MeetingRecording recording);  // Returns the id.
    void                   wake();
    Task<>                 work();
    Task<>                 find_unfinished();
    void                   halt();
    Task<>                 read_list();

    SettingsStore &                     settings_;
    MeetingHost                         host_;
    std::shared_ptr<MeetingRecording>   recording_;  // Only functions on the queue use what it points to.
    std::shared_ptr<MeetingRecording>   old_;        // A meeting that a crash cut off. It waits while another one runs.
    std::vector<Meeting>                unfinished_; // The next ones, the oldest last.
    std::optional<Meeting>              current_;
    std::vector<MeetingLine>            lines_;
    std::array<Input, 2>                inputs_;
    Clock::time_point                   started_;
    bool                                paused_ = false, muted_ = false, dictating_ = false, listening_ = false;
    bool                                writing_ = false, working_ = false, more_ = false;
    std::stop_source                    stop_;  // Of the part at the speech model.
    std::vector<Meeting>                list_;
    uint64_t                            last_list_ = 0;
    std::shared_ptr<const MeetingIndex> index_;
    Alive                               alive_;
    SerialQueue                         queue_{ "local.cex.meetings", Qos::user };  // Last, so that it stops first.
};

}  // namespace cex
