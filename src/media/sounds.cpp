#include "synth.hpp"

namespace cex {

struct Sounds::Impl {
    Timer idle;  // Closes the device.
    // The rest belongs to the queue: a device can need 100 ms to start.
    std::unique_ptr<Speaker>                   speaker;
    Sound                                      style = Sound::off;
    std::array<std::shared_ptr<const Clip>, 5> clips;  // Of the style.
    SerialQueue                                queue{ "local.cex.sounds", Qos::interactive };  // The last member, so its jobs end first.
};

Sounds::Sounds(const SettingsStore & settings) : Sounds(settings, system_speaker()) {}
Sounds::Sounds(const SettingsStore & settings, std::unique_ptr<Speaker> speaker) : settings_(settings), impl_(std::make_unique<Impl>()) { impl_->speaker = std::move(speaker); }
Sounds::~Sounds() = default;

void Sounds::prepare() { run(settings_->sfx_preset, {}, 4s); }
// The device stays open between the first and the last sound of a dictation, so the last one comes at once.
void Sounds::play(Cue cue) { run(settings_->sfx_preset, cue, cue == Cue::start ? 60s : 4s); }
void Sounds::preview(Sound style) { run(style, Cue::start, 4s); }

void Sounds::run(Sound style, std::optional<Cue> cue, std::chrono::seconds stay) {
    const float volume = float(settings_->sfx_volume);
    if (style == Sound::off || volume <= 0.001f || cue == Cue::done) return;
    impl_->queue.run([i = impl_.get(), style, cue, volume] {
        if (std::exchange(i->style, style) != style)
            for (size_t c = 0; c < i->clips.size(); ++c) i->clips[c] = std::make_shared<const Clip>(cue_clip(style, Cue(c)));
        if (!cue) i->speaker->open();
        else if (const auto & clip = i->clips[size_t(*cue)]; !clip->empty()) i->speaker->play(clip, volume);
    });
    impl_->idle = Timer::once(stay, [i = impl_.get()] { i->queue.run([i] { i->speaker->close(); }); }, 1s);
}

}  // namespace cex
