#include "output.hpp"

#include "../audio/hal.hpp"
#include "../base/apple.h"
#include "../base/log.hpp"
#include "../system/permissions.hpp"
#include "muffle.hpp"
#include "players.hpp"

#import <AppKit/AppKit.h>
#import <AudioToolbox/AudioToolbox.h>
#include <algorithm>

namespace cex {
namespace {

constexpr auto kDefault = kAudioHardwarePropertyDefaultOutputDevice;
constexpr auto kVolume  = hal::property(kAudioHardwareServiceDeviceProperty_VirtualMainVolume, kAudioObjectPropertyScopeOutput);

// The switch for all channels, or the ones for the two channels of a device without it.
AudioObjectPropertyAddress mute_switch(UInt32 channel) { return { kAudioDevicePropertyMute, kAudioObjectPropertyScopeOutput, channel }; }

template <class T> bool set(AudioObjectID device, const AudioObjectPropertyAddress & what, T value) {
    return device != kAudioObjectUnknown && AudioObjectSetPropertyData(device, &what, 0, nullptr, sizeof value, &value) == noErr;
}
AudioObjectID find(const std::string & uid) {
    constexpr auto       what  = hal::property(kAudioHardwarePropertyTranslateUIDToDevice);
    const CFStringRef    text  = (__bridge CFStringRef) ns(uid);
    AudioObjectID        id    = kAudioObjectUnknown;
    UInt32               bytes = sizeof id;
    AudioObjectGetPropertyData(kAudioObjectSystemObject, &what, sizeof text, &text, &bytes, &id);
    return id;
}

class SystemOutput final : public Output {
  public:
    std::string device() override {
        return hal::text(hal::get<AudioObjectID>(kAudioObjectSystemObject, hal::property(kDefault)).value_or(kAudioObjectUnknown), kAudioDevicePropertyDeviceUID);
    }
    std::shared_ptr<void> watch(Fn<void()> changed) override { return std::make_shared<hal::Watch>(kAudioObjectSystemObject, kDefault, std::move(changed)); }

    bool playing() override {
        const auto processes = hal::list<AudioObjectID>(kAudioObjectSystemObject, hal::property(kAudioHardwarePropertyProcessObjectList));
        return std::ranges::any_of(processes, [](AudioObjectID p) { return hal::get<UInt32>(p, hal::property(kAudioProcessPropertyIsRunningOutput)) == 1u && !is_ours(p); });
    }

    std::optional<float> volume(const std::string & uid) override { return hal::get<Float32>(find(uid), kVolume); }
    bool                 set_volume(const std::string & uid, float volume) override { return set(find(uid), kVolume, std::clamp(volume, 0.f, 1.f)); }

    std::optional<bool> muted(const std::string & uid) override {
        const auto id = find(uid);
        for (const UInt32 channel : { 0u, 1u })
            if (const auto on = hal::get<UInt32>(id, mute_switch(channel))) return *on != 0;
        return {};
    }
    bool set_muted(const std::string & uid, bool on) override {
        const auto   id    = find(uid);
        const UInt32 value = on;
        if (set(id, mute_switch(kAudioObjectPropertyElementMain), value)) return true;
        const bool left = set(id, mute_switch(1), value), right = set(id, mute_switch(2), value);
        return left || right;
    }

    bool muffle() override {
        // Without the permission, macOS gives silence to the tap and mutes the other apps.
        if (const auto access = ask_macos(Permission::system_audio); access != Access::granted) {
            if (access == Access::unknown) on_main([] { Permissions().request(Permission::system_audio); });
            return false;
        }
        const auto ok = muffle_.start();
        if (!ok) log("no muffle: {}", ok.error().message);
        return ok.has_value();
    }
    void unmuffle(const Fn<bool()> & again) override { muffle_.stop(again); }
    void forget_muffle() override { muffle_.forget(); }

    std::shared_ptr<void> pause_players() override {
        std::vector<MediaPlayer> running;
        for (const auto & p : kMediaPlayers)
            if ([NSRunningApplication runningApplicationsWithBundleIdentifier:ns(p.bundle_id)].count) running.push_back(p);
        return cex::pause_players(running);
    }

  private:
    Muffle muffle_;
};

}  // namespace

std::unique_ptr<Output> system_output() { return std::make_unique<SystemOutput>(); }

}  // namespace cex
