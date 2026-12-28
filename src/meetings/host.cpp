#include "../asr/speech.hpp"
#include "../audio/system_audio.hpp"
#include "../system/apps.hpp"
#include "meetings.hpp"

namespace cex {
namespace {

struct MicrophoneSource {
    Subscription                          failed;
    std::unique_ptr<Microphone::Listener> listener;
};

Task<Result<std::string>> words_of(Speech & speech, const Fn<void()> & load_model, const Fn<SpeechOptions()> & options, Pcm pcm, std::stop_token stop) {
    if (speech.state() == Speech::State::empty) load_model();
    if (speech.state() == Speech::State::empty || speech.state() == Speech::State::failed) co_return std::unexpected(kNoSpeechModel);
    const auto t = co_await speech.transcribe(std::move(pcm), options(), std::move(stop));
    co_return t.transform([](const Transcript & x) { return x.text; });
}

}  // namespace

MeetingHost system_meeting_host(Microphone & microphone, Speech & speech, Fn<void()> load_model, Fn<SpeechOptions()> options) {
    return {
        .listen = [&microphone](MeetingTrack t, Fn<void(const AudioBlock &)> block, Fn<void(const std::string &)> lost) -> Result<std::shared_ptr<void>> {
            if (t == MeetingTrack::system) {
                auto sound = SystemAudio::listen(std::move(block), std::move(lost));
                return sound ? Result<std::shared_ptr<void>>(std::shared_ptr<SystemAudio>(std::move(*sound))) : std::unexpected(sound.error());
            }
            auto listener = microphone.listen(0ms, std::move(block));
            if (!listener) return std::unexpected(listener.error());
            return std::make_shared<MicrophoneSource>(microphone.failed.connect(std::move(lost)), std::move(*listener));
        },
        .transcribe = [&speech, load = std::move(load_model), options = std::move(options)](Pcm pcm, std::stop_token stop) {
            return words_of(speech, load, options, std::move(pcm), std::move(stop));
        },
        .trash = trash_file,
    };
}

}  // namespace cex
