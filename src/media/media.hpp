// The sounds of the app, and what happens to other audio during a dictation. Main thread only.
//
//   Sounds          sounds(settings);
//   OtherAudioGuard guard(data_path("other-audio.json"));
//   sounds.prepare();                                  // The user pressed the key.
//   sounds.play(Cue::start);                           // `StartGate` in start_gate.hpp tells when.
//   guard.engage(settings->while_dictating_media);
//   guard.release();                                   // The recording ends.
#pragma once
#include "../base/async.hpp"
#include "../store/settings.hpp"

namespace cex {

enum class Cue : uint8_t { start, stop, done, cancel, error };

// All styles, in the order of the settings page.
struct SoundStyle {
    Sound            style;
    std::string_view label, detail;
};
inline constexpr SoundStyle kSoundStyles[] = {
    { Sound::off, "Off", "Silent" },
    { Sound::taptic, "Taptic", "Dry 12 ms haptic micro-tick" },
    { Sound::felt, "Felt", "Quiet damped felt tap" },
    { Sound::drop, "Drop", "Tiny water droplet" },
    { Sound::whisper, "Whisper", "Barely-there soft air tick" },
    { Sound::soft, "Soft tone", "Warm, rounded blips" },
    { Sound::thock, "Thock", "Deep, creamy keyboard key" },
    { Sound::kalimba, "Kalimba", "Warm kalimba motif" },
    { Sound::wood, "Wood", "Marimba & wood blocks" },
    { Sound::analog, "Warm synth", "Mellow analogue synth" },
    { Sound::click, "Click", "Mechanical key clicks" },
    { Sound::classic, "Classic keys", "Two clicks, soft swish" },
    { Sound::subtle, "Subtle chime", "Soft upward micro-chime" },
};

class Speaker;

// Plays the sound for an event, in the style and with the volume of the settings.
class Sounds : NoCopy {
  public:
    explicit Sounds(const SettingsStore & settings);
    Sounds(const SettingsStore & settings, std::unique_ptr<Speaker> speaker);  // For tests.
    ~Sounds();
    void prepare();  // Before a dictation: the output device is ready when the cue comes.
    void play(Cue cue);
    void preview(Sound style);  // In the settings.

  private:
    struct Impl;
    void                  run(Sound style, std::optional<Cue> cue, std::chrono::seconds stay);
    const SettingsStore & settings_;
    std::unique_ptr<Impl> impl_;
};

class Output;

// Lowers, muffles, mutes, or pauses other audio. `release` and the destructor bring it back. All work happens on another
// thread, because a Bluetooth device can need some time.
class OtherAudioGuard : NoCopy {
  public:
    // The file holds the old volume during a dictation. The constructor uses it to repair the volume after a crash.
    explicit OtherAudioGuard(std::string state_file = {});
    OtherAudioGuard(std::unique_ptr<Output> output, std::string state_file);  // For tests.
    ~OtherAudioGuard();
    void engage(OtherAudio what);
    void release();
    // After a crash: brings the volume back that the last run did not restore.
    static void recover(const std::string & state_file);

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace cex
