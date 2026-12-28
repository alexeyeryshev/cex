#include "media.hpp"
#include "output.hpp"

#include "../base/fields.hpp"
#include "../base/files.hpp"

#include <atomic>
#include <cmath>
#include <thread>

namespace cex {
namespace {

constexpr double kDucked = 0.2, kSameVolume = 0.025;

// What the guard changed on a device. A device can go away and come back, for example headphones.
struct Change {
    std::string device;
    bool        mute = false;                           // The mute switch. If not, the volume:
    double      before = 0, target = 0, applied = -1;  // Some devices round the target to `applied`. -1: the fade did not end.
};

}  // namespace
template <> inline constexpr auto kFields<Change> =
    std::tuple{ Field{ "device", &Change::device }, Field{ "mute", &Change::mute }, Field{ "before", &Change::before }, Field{ "target", &Change::target }, Field{ "applied", &Change::applied } };

struct OtherAudioGuard::Impl {
    std::atomic<OtherAudio> wanted = OtherAudio::nothing;  // The main thread writes it.
    std::shared_ptr<void>   watch;
    Timer                   idle;

    // The rest belongs to the queue.
    std::unique_ptr<Output> output;
    std::string             state_file;
    std::vector<Change>     changes;
    std::shared_ptr<void>   paused;
    bool                    muffled = false;
    SerialQueue             queue{ "local.cex.other-audio", Qos::interactive };  // The last member, so its jobs end first.

    void save() const {
        if (state_file.empty()) return;
        if (changes.empty()) (void) remove_file(state_file);
        else (void) write_file(state_file, to_json(changes));
    }

    // Moves the volume in small steps until `stop` is true. Returns the last volume, or nothing if the device refuses it.
    std::optional<double> fade(const std::string & device, double from, double to, std::chrono::milliseconds time, const Fn<bool()> & stop) const {
        const int steps = std::abs(to - from) < 0.008 ? 1 : 12;
        double    now   = from;
        for (int i = 1; i <= steps && !stop(); ++i) {
            const double t = double(i) / steps;
            now            = std::lerp(from, to, t * t * (3 - 2 * t));
            if (!output->set_volume(device, float(now))) return {};
            if (i < steps) std::this_thread::sleep_for(time / steps);
        }
        return now;
    }

    // The file comes before the change: a crash must not leave a low volume.
    void lower(double factor, double least) {
        const auto device = output->device();
        const auto volume = output->volume(device);
        if (!volume || *volume <= least) return;
        auto & c = changes.emplace_back(Change{ .device = device, .before = *volume, .target = *volume * factor });
        save();
        c.target  = fade(device, c.before, c.target, 120ms, [this] { return wanted == OtherAudio::nothing; }).value_or(c.before);
        c.applied = output->volume(device).value_or(float(c.target));
        save();
    }
    void mute() {
        const auto device = output->device();
        const auto muted  = output->muted(device);
        if (muted == true) return;
        if (!muted) return lower(0, 0.005);  // Some displays and headsets have no mute switch.
        changes.push_back({ .device = device, .mute = true });
        save();
        output->set_muted(device, true);
    }
    // Repairs the devices that are there now. The others wait for the next dictation, or for the next start of the app.
    void bring_back() {
        if (changes.empty()) return;
        std::erase_if(changes, [this](const Change & c) {
            if (c.mute) return output->muted(c.device) == false || output->set_muted(c.device, false);
            const auto now  = output->volume(c.device);
            const auto same = [&](double v) { return std::abs(*now - v) <= kSameVolume; };
            if (now && c.applied >= 0 && !same(c.target) && !same(c.applied)) return true;  // The user moved the volume, so it stays.
            return fade(c.device, now ? *now : c.before, c.before, 180ms, [] { return false; }).has_value();
        });
        save();
    }

    void start() {
        bring_back();
        const OtherAudio what = wanted;
        if (what == OtherAudio::mute) return mute();
        if (what == OtherAudio::nothing || !output->playing()) return;
        if (what == OtherAudio::pause) {
            if (!paused) paused = output->pause_players();
        } else if (what == OtherAudio::duck || !(muffled = output->muffle())) {
            lower(kDucked, 0.03);
        }
    }
    void end() {
        const Fn<bool()> again = [this] { return wanted != OtherAudio::nothing; };
        if (std::exchange(muffled, false)) output->unmuffle(again);
        if (!again()) paused.reset();
        bring_back();
    }
};

OtherAudioGuard::OtherAudioGuard(std::string state_file) : OtherAudioGuard(system_output(), std::move(state_file)) {}
OtherAudioGuard::OtherAudioGuard(std::unique_ptr<Output> output, std::string state_file) : impl_(std::make_unique<Impl>()) {
    impl_->output     = std::move(output);
    impl_->state_file = std::move(state_file);
    if (!file_exists(impl_->state_file)) return;
    impl_->queue.run([i = impl_.get()] {
        if (const auto text = read_file(i->state_file, 1 << 16)) i->changes = from_json<std::vector<Change>>(*text).value_or(std::vector<Change>());
        i->bring_back();
    });
}
OtherAudioGuard::~OtherAudioGuard() { release(); }

void OtherAudioGuard::engage(OtherAudio what) {
    auto * i = impl_.get();
    if (what == OtherAudio::nothing || i->wanted != OtherAudio::nothing) return;
    i->wanted = what;
    i->idle.stop();
    i->queue.run([i] { i->start(); });
    // Headphones that connect now must not play at the full volume, and the old device must get its volume back.
    if (what != OtherAudio::pause) i->watch = i->output->watch([i] { i->queue.run([i] { i->end(), i->start(); }); });
}

void OtherAudioGuard::release() {
    auto *     i   = impl_.get();
    const auto was = i->wanted.exchange(OtherAudio::nothing);
    if (was == OtherAudio::nothing) return;
    i->watch.reset();
    i->queue.run([i] { i->end(); });
    // The filter needs some time to start, so it stays ready for the next dictation.
    if (was == OtherAudio::muffle) i->idle = Timer::once(120s, [i] { i->queue.run([i] { i->output->forget_muffle(); }); }, 10s);
}

void OtherAudioGuard::recover(const std::string & state_file) { const OtherAudioGuard guard(state_file); }

}  // namespace cex
